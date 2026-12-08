"""push_ota：检查护栏 → 上传 bin（文件名 = sha256）→ 登记 ELF → 发 ota 命令。

护栏全在这里，不管谁调（人、agent、autopilot）都要过：
  1. 工作区干净，HEAD 有 devlink-gate 的通过记录，且记录里的 bin sha256 就是现在这个 bin；
  2. bin 的修改时间晚于 HEAD 的 commit 时间；
  3. 限速：最近一小时 OTA 次数 < ota.max_per_hour（默认 4）；
  4. autopilot 轮次里（环境变量 S3G_DEVLINK_CYCLE）另加：autopilot 没熔断、在 autopilot 分支上、
     本轮只多了 1 个 commit 且是 base 的后代、本轮还没推过、
     从「上次成功推送的 commit（没推过就是 autopilot 启动时的基线，ap_state.push_base）」到 HEAD 的完整差异
     没碰受保护路径（gate 会执行或读取的东西：测试、构建入口和配置、README、tools/devlink/；
     固件里的「救命代码」：OTA、签名、自检、帧编解码、命令解析、Kconfig），也没改 main/ble.c 里 devlink 的那几行。
通过后 ota 命令带 sig = HMAC-SHA256(密钥, "<sid>|<size>|<sha256>|<url>")，密钥是 [ota] key（默认 ~/.s3gate-devlink/ota.key）。
"""

from __future__ import annotations

import fnmatch
import hashlib
import hmac
import os
import shlex
import shutil
import subprocess
import time
import urllib.request
from pathlib import Path

from . import store
from .config import Config
from .gate import find_artifacts, git, sha256_file
from .mqttpub import publish_down


class Refused(Exception):
    """护栏拒绝。信息直接给 agent 看。"""


# 受保护路径，两类。配置里的 protected_paths 只能往上加。
# 1. gate 会执行或读取的：autopilot 改了就等于改了自己的考卷。
# 2. 固件里的「救命代码」：OTA 下载和切换、签名验证、自检判定、帧编解码、命令解析、devlink 的 Kconfig。
#    改坏了，新固件可能转正以后再也收不到 OTA，修好的固件推不进去。这些只能由人审核后手动推送。
# 以 / 结尾 = 整个目录；带 * ? [ 的按 fnmatch（* 也匹配 /）；其余是完整路径
PROTECTED = ["tools/devlink/", "README.md", "test/", "tools/idf.sh", "tools/idf-devlink.sh", "sdkconfig.devlink", "CMakeLists.txt", "components/*/CMakeLists.txt",
             "sdkconfig.defaults", "partitions.csv",
             "components/devlink/devlink.c", "components/devlink/Kconfig",
             "components/devlink/dl_ota*", "components/devlink/dl_valid*", "components/devlink/dl_sig*",
             "components/devlink/dl_frame*", "components/devlink/dl_cmd*", "components/devlink/dl_evfmt*"]

# 只保护文件里的几行：main/ble.c 还承载 MotoNav、码表传感器（CSC、心率、功率）、OBD、音乐等全部蓝牙功能，
# 整份保护会让 autopilot 修不了蓝牙的 bug。差异里增删的行、或改动所在函数（hunk 头）含这些字样就拒绝：
# devlink 下行命令的分流（#DL, → devlink_on_cmd）和 devlink 用的发送接口。
# 没覆盖到的改法（比如删掉分流后的 return）由新固件自检的端到端确认兜底：回路不通就收不到 e2e_ack，自动回滚。
PROTECTED_LINES = {
    "main/ble.c": ["#DL,", "devlink", "ble_phone_bin", "ble_phone_mtu", "ble_phone_rssi", "ble_phone_bulk_ms",
                   "s_dl_bulk_ms"],
}


def ap_cfg(cfg: Config) -> dict:
    a = cfg.extra.get("autopilot", {})
    extra = [p for p in a.get("protected_paths", []) if p not in PROTECTED]
    return {
        "branch": a.get("branch", "devlink-auto"),
        "protected": PROTECTED + extra,
    }


def is_protected(path: str, pats: list[str]) -> bool:
    for p in pats:
        if p.endswith("/"):
            if path.startswith(p):
                return True
        elif any(c in p for c in "*?["):
            if fnmatch.fnmatchcase(path, p):
                return True
        elif path == p:
            return True
    return False


def protected_lines_touched(repo: Path, since: str, head: str) -> list[str]:
    """PROTECTED_LINES 里的文件：since..head 的差异碰到受保护的行就返回「文件: 那一行」。"""
    hits = []
    for path, marks in PROTECTED_LINES.items():
        d = git(repo, "diff", "-U0", since, head, "--", path)
        for ln in d.splitlines():
            if ln.startswith(("+++", "---")):
                continue
            if ln.startswith("@@"):
                text = ln.split("@@", 2)[-1]   # hunk 头后面是改动所在的函数
            elif ln[:1] in "+-":
                text = ln[1:]
            else:
                continue
            if any(m in text for m in marks):
                hits.append(f"{path}: {text.strip()[:80]}")
    return hits


def ota_key(cfg: Config) -> bytes:
    p = cfg.ota.key
    if not p.exists():
        raise Refused(f"找不到 OTA 签名密钥 {p}。生成（固件构建读同一个文件）：\n"
                      f"  head -c 32 /dev/urandom > {p} && chmod 600 {p}")
    k = p.read_bytes()
    if len(k) != 32:
        raise Refused(f"OTA 签名密钥 {p} 应为 32 字节原始二进制，现在 {len(k)} 字节")
    return k


def ota_sig(key: bytes, sid: int, size: int, sha256: str, url: str) -> str:
    return hmac.new(key, f"{sid}|{size}|{sha256}|{url}".encode(), hashlib.sha256).hexdigest()


def max_per_hour(cfg: Config) -> int:
    return int(cfg.extra.get("ota", {}).get("max_per_hour", 4))


def check_guards(cfg: Config, db, repo: Path, bin_p: Path, bin_sha: str, cycle: int | None) -> tuple[str, float]:
    """通过返回 (HEAD sha, commit 时间)，不通过抛 Refused。"""
    dirty = git(repo, "status", "--porcelain", "--untracked-files=no")
    if dirty:
        raise Refused(f"工作区有未提交的改动，bin 对不上任何 commit：{dirty[:200]}")
    head = git(repo, "rev-parse", "HEAD")
    cts = float(git(repo, "log", "-1", "--format=%ct"))
    g = db.execute(
        "SELECT tests_ok, build_ok, bin_sha256 FROM gate_runs WHERE commit_sha=? ORDER BY id DESC LIMIT 1", (head,)
    ).fetchone()
    if not g:
        raise Refused(f"commit {head[:12]} 没有 devlink-gate 记录。先跑 devlink-gate（主机测试 + 构建）")
    if not (g["tests_ok"] and g["build_ok"]):
        raise Refused(f"commit {head[:12]} 的 gate 记录不通过（测试={g['tests_ok']} 构建={g['build_ok']}），不推送")
    if g["bin_sha256"] != bin_sha:
        raise Refused("现在的 bin 不是 gate 那次构建出来的（sha256 不同），重跑 devlink-gate")
    if bin_p.stat().st_mtime <= cts:
        raise Refused("bin 比 HEAD 的 commit 旧，重跑 devlink-gate")
    limit = max_per_hour(cfg)
    n = db.execute("SELECT COUNT(*) FROM ota_sessions WHERE ts > ?", (time.time() - 3600,)).fetchone()[0]
    if n >= limit:
        raise Refused(f"限速：最近一小时已经推了 {n} 次（上限 {limit}），稍后再推")
    if cycle is not None:
        a = ap_cfg(cfg)
        halted = db.execute("SELECT v FROM ap_state WHERE k='halted'").fetchone()
        if halted and halted[0]:
            raise Refused(f"autopilot 已熔断：{halted[0]}")
        c = db.execute("SELECT base_commit, ota_sid FROM cycles WHERE id=?", (cycle,)).fetchone()
        if not c:
            raise Refused(f"没有 autopilot 轮次 {cycle}")
        if c["ota_sid"]:
            raise Refused("本轮已经推过一次")
        br = git(repo, "rev-parse", "--abbrev-ref", "HEAD")
        if br != a["branch"]:
            raise Refused(f"autopilot 只能从分支 {a['branch']} 推，现在在 {br}")
        base = c["base_commit"]
        r = subprocess.run(["git", "-C", str(repo), "merge-base", "--is-ancestor", base, head])
        if r.returncode != 0:
            raise Refused("HEAD 不是本轮起点的后代（分支只能前进）")
        n = int(git(repo, "rev-list", "--count", f"{base}..{head}"))
        if n != 1:
            raise Refused(f"每轮只能有 1 个 commit，本轮有 {n} 个")
        pb = db.execute("SELECT v FROM ap_state WHERE k='push_base'").fetchone()
        since = pb[0] if pb and pb[0] else base
        r = subprocess.run(["git", "-C", str(repo), "merge-base", "--is-ancestor", since, head])
        if r.returncode != 0:
            raise Refused(f"HEAD 不是上次推送（{since[:12]}）的后代")
        files = git(repo, "diff", "--name-only", since, head).splitlines()
        bad = sorted({f for f in files if is_protected(f, a["protected"])})
        if bad:
            raise Refused(f"从上次推送 {since[:12]} 到 HEAD 改了受保护的路径：{', '.join(bad)}")
        lines = protected_lines_touched(repo, since, head)
        if lines:
            raise Refused(f"从上次推送 {since[:12]} 到 HEAD 改了受保护的路径（devlink 的分流）：{'; '.join(lines[:5])}")
    return head, cts


def upload(cfg: Config, src: Path, name: str, dry_run: bool) -> str:
    """upload_target 带冒号（host:/dir）走 scp，否则当本地目录直接拷贝（测试用）。返回做了什么。"""
    t = cfg.ota.upload_target
    if not t:
        raise Refused("配置里没有 [ota] upload_target")
    if ":" in t and not t.startswith("/"):
        cmd = ["scp", "-q", "-o", "BatchMode=yes", str(src), f"{t.rstrip('/')}/{name}"]
        desc = " ".join(shlex.quote(x) for x in cmd)
        if dry_run:
            return "dry-run，未执行：" + desc
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=300)
        if r.returncode != 0:
            raise Refused(f"scp 失败：{r.stderr.strip()[:300]}")
        return desc
    dst = Path(t).expanduser() / name
    if dry_run:
        return f"dry-run，未执行：cp {src} {dst}"
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(src, dst)
    return f"cp {src} {dst}"


def verify_http(url: str, size: int) -> str | None:
    try:
        req = urllib.request.Request(url, method="HEAD")
        with urllib.request.urlopen(req, timeout=10) as r:
            n = int(r.headers.get("Content-Length", -1))
    except Exception as e:
        return f"HEAD {url} 失败：{e}"
    if n != size:
        return f"HEAD {url} 长度 {n}，应为 {size}"
    return None


def push_ota(cfg: Config, dev: str, build_dir: Path | None = None, dry_run: bool = False) -> str:
    db = store.connect(cfg.db)
    bd = Path(build_dir).expanduser() if build_dir else cfg.ota.build_dir
    if not bd or not bd.exists():
        raise Refused(f"构建目录不存在：{bd}（参数 build_dir 或配置 [ota] build_dir）")
    bin_p, elf_p = find_artifacts(bd)
    repo = Path(git(bd.parent if bd.name.startswith("build") else bd, "rev-parse", "--show-toplevel"))
    bin_sha = sha256_file(bin_p)
    size = bin_p.stat().st_size
    elf_sha = sha256_file(elf_p)
    cyc = os.environ.get("S3G_DEVLINK_CYCLE")
    cycle = int(cyc) if cyc else None
    head, _ = check_guards(cfg, db, repo, bin_p, bin_sha, cycle)
    key = ota_key(cfg)
    if not cfg.ota.http_base:
        raise Refused("配置里没有 [ota] http_base")
    url = f"{cfg.ota.http_base}/{bin_sha}"
    did = upload(cfg, bin_p, bin_sha, dry_run)
    if dry_run:
        return f"dry-run 通过护栏。commit {head[:12]}，bin {size} 字节 sha256 {bin_sha[:16]}…，fw {elf_sha[:16]}\n{did}\n会发：ota url={url}"
    if cfg.ota.verify_http:
        err = verify_http(url, size)
        if err:
            raise Refused(f"上传后 HTTP 核对不过，没发 ota 命令：{err}")
    # 登记 ELF：崩溃转储靠 fw（ELF sha 前缀，coredump.fw_match）找它
    cfg.elf_dir.mkdir(parents=True, exist_ok=True)
    elf_dst = cfg.elf_dir / f"{elf_sha[:16]}.elf"
    shutil.copyfile(elf_p, elf_dst)
    db.execute(
        "INSERT OR REPLACE INTO elfs(sha16, elf_sha256, path, bin_sha256, src, reg_ts) VALUES(?,?,?,?,?,?)",
        (elf_sha[:16], elf_sha, str(elf_dst), bin_sha, f"{repo}@{head[:12]}", time.time()),
    )
    sid = (db.execute("SELECT COALESCE(MAX(sid), 0) FROM ota_sessions").fetchone()[0]) + 1
    cmd = {"op": "ota", "url": url, "size": size, "sha256": bin_sha, "sid": sid,
           "sig": ota_sig(key, sid, size, bin_sha, url)}
    publish_down(cfg, dev, cmd, allow_ota=True)
    now = time.time()
    db.execute(
        "INSERT INTO ota_sessions(sid, dev, ts, url, size, sha256, fw, last_state, last_ts, commit_sha, cycle) "
        "VALUES(?,?,?,?,?,?,?,?,?,?,?)",
        (sid, dev, now, url, size, bin_sha, elf_sha[:16], "sent", now, head, cycle),
    )
    db.execute("INSERT INTO sent(dev, ts, op, json) VALUES(?,?,?,?)", (dev, now, "ota", str(cmd)))
    if cycle is not None:
        db.execute("UPDATE cycles SET ota_sid=? WHERE id=?", (sid, cycle))
        # 下一轮的受保护路径从这里比
        db.execute("INSERT INTO ap_state(k, v) VALUES('push_base', ?) ON CONFLICT(k) DO UPDATE SET v=excluded.v", (head,))
    db.commit()
    return f"已推送 sid={sid} commit {head[:12]} fw {elf_sha[:16]} {size} 字节\n{did}\nota 命令已发，等 OTA 事件（recv/ready/applied）和 valid"
