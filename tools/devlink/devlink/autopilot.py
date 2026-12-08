"""autopilot：常驻，盯着 devlink 库里的触发事件，一轮一轮地让无头 Claude Code 修固件、过 gate、推 OTA。

触发（只看 autopilot 第一次启动或上次 --resume 之后的）：
  core      崩溃转储处理完（parsed / no_elf / parse_error / incomplete）
  auto_mark 设备自己打的标记
  voice     语音标记转写完（文字就是骑手的口头需求）
  rollback  bridge 判定的回滚（events.ev='_rollback'）
同一时刻只跑一轮；跑的时候来的事件排队，下一轮一起处理（同类合并）。

护栏在代码里：
  - push_ota 自己查 gate 记录、限速、本轮 commit 数、分支、受保护路径（从上次成功推送比，见 ota.py）；
  - 这里每轮结束查：main 没动、分支只前进；没推出去的 commit（被拒、gate 不过、推送后又提交的）
    存成补丁后把分支退回上次成功推送的 commit（ap_state.push_base；没推过就是 autopilot 第一轮开始时的 HEAD），
    只动 autopilot 专用 worktree；
  - 熔断：同一崩溃签名在修复推送后又出现 crash_repeat_limit 次，或回滚 rollback_limit 次 → 停，journal 写「需要人处理」。
"""

from __future__ import annotations

import argparse
import fcntl
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import time
from pathlib import Path

from . import config as cfgmod
from . import store
from .bridge import emit, log

DEVLINK_DIR = Path(__file__).resolve().parents[1]
PROMPT_FILE = DEVLINK_DIR / "autopilot" / "prompt.md"
MCP_TOOLS = ["status", "logs", "metrics", "events", "marks", "coredumps", "send", "push_ota"]


def apc(cfg: cfgmod.Config) -> dict:
    a = cfg.extra.get("autopilot", {})
    ex = lambda v: str(Path(v).expanduser()) if v else v  # noqa: E731
    return {
        "repo": ex(a.get("repo", "~/Documents/Code_Projects/S3-Gate")),
        "worktree": ex(a.get("worktree", "~/Documents/Code_Projects/S3-Gate-devlink-auto")),
        "branch": a.get("branch", "devlink-auto"),
        "base": a.get("base", "main"),
        "device": a.get("device") or None,
        "claude_cmd": a.get("claude_cmd", ["claude"]),
        "model": a.get("model") or None,
        "max_budget_usd": a.get("max_budget_usd", 5),
        "timeout_s": int(a.get("timeout_s", 3600)),
        "poll_s": float(a.get("poll_s", 5)),
        "crash_repeat_limit": int(a.get("crash_repeat_limit", 2)),
        "rollback_limit": int(a.get("rollback_limit", 2)),
        "valid_wait_s": int(a.get("valid_wait_s", 7200)),
    }


def git(repo, *args, check=True) -> str:
    r = subprocess.run(["git", "-C", str(repo), *args], capture_output=True, text=True)
    if check and r.returncode != 0:
        raise RuntimeError(f"git {' '.join(args)}：{r.stderr.strip()}")
    return r.stdout.strip()


def gate_command(cfg: cfgmod.Config) -> str:
    uv = shutil.which("uv") or "uv"
    return f"{uv} run --project {DEVLINK_DIR} devlink-gate --config {cfg.path}"


def allowed_tools(cfg: cfgmod.Config) -> list[str]:
    """精确列出无头 Claude 能用的工具。没有 git push/reset/checkout、没有 rm、没有任意 shell。"""
    return [
        "Read", "Edit", "Write", "Glob", "Grep",
        *[f"mcp__devlink__{t}" for t in MCP_TOOLS],
        f"Bash({gate_command(cfg)}*)",
        "Bash(tools/idf-devlink.sh build*)",
        "Bash(cc *)",
        "Bash(/tmp/test_*)",
        "Bash(git add*)",
        "Bash(git commit*)",
        "Bash(git status*)",
        "Bash(git diff*)",
        "Bash(git log*)",
        "Bash(git show*)",
    ]


class Autopilot:
    def __init__(self, cfg: cfgmod.Config):
        self.cfg = cfg
        self.a = apc(cfg)
        cfg.ensure_dirs()
        self.db = store.connect(cfg.db)
        self.journal = cfg.home / "journal.md"
        self.cycle_dir = cfg.home / "cycles"
        self.cycle_dir.mkdir(parents=True, exist_ok=True)
        self.stop = False

    # ---------- 状态 ----------
    def state(self, k: str) -> str | None:
        r = self.db.execute("SELECT v FROM ap_state WHERE k=?", (k,)).fetchone()
        return r[0] if r else None

    def set_state(self, k: str, v: str | None) -> None:
        self.db.execute("INSERT INTO ap_state(k, v) VALUES(?,?) ON CONFLICT(k) DO UPDATE SET v=excluded.v", (k, v))
        self.db.commit()

    def since(self) -> float:
        s = self.state("since")
        if s is None:
            s = str(time.time())
            self.set_state("since", s)
        return float(s)

    def write_journal(self, text: str) -> None:
        new = not self.journal.exists()
        with open(self.journal, "a", encoding="utf-8") as f:
            if new:
                f.write("# S3-Gate autopilot 记录\n\n每轮一节。看「需要人处理」就行。\n\n")
            f.write(text.rstrip() + "\n\n")

    def halt(self, reason: str) -> None:
        if self.state("halted"):
            return
        self.set_state("halted", reason)
        emit("HALT", reason=reason)
        self.write_journal(
            f"## 需要人处理 · {time.strftime('%Y-%m-%d %H:%M')}\n\nautopilot 已熔断，不再自动修改和推送：{reason}\n\n"
            f"处理完后恢复：`uv run --project tools/devlink devlink-autopilot --resume`"
        )

    # ---------- 触发 ----------
    def collect(self) -> list[dict]:
        since = self.since()
        seen = "NOT EXISTS (SELECT 1 FROM ap_seen s WHERE s.kind=? AND s.ref=x.id)"
        out = []
        for r in self.db.execute(
            f"SELECT x.* FROM coredumps x WHERE x.rx_ts>=? AND x.status IN ('parsed','no_elf','parse_error','incomplete') AND {seen}",
            (since, "core"),
        ):
            out.append({"kind": "core", "ref": r["id"], "dev": r["dev"], "ts": r["rx_ts"], "sig": r["sig"],
                        "text": f"崩溃转储 #{r['id']} fw={r['fw']} 状态={r['status']} sig={r['sig']}：{(r['summary'] or '')[:300]}"})
        for r in self.db.execute(f"SELECT x.* FROM events x WHERE x.rx_ts>=? AND x.ev='auto_mark' AND {seen}", (since, "auto_mark")):
            out.append({"kind": "auto_mark", "ref": r["id"], "dev": r["dev"], "ts": r["rx_ts"],
                        "text": f"设备自动标记 {time.strftime('%H:%M:%S', time.localtime(r['rx_ts']))}：{r['json'][:300]}"})
        for r in self.db.execute(
            f"SELECT x.* FROM marks x WHERE x.rx_ts>=? AND x.transcript_status='done' AND COALESCE(x.transcript,'')!='' AND {seen}",
            (since, "voice"),
        ):
            out.append({"kind": "voice", "ref": r["id"], "dev": r["dev"], "ts": r["rx_ts"],
                        "text": f"语音标记 {r['mark_id']}（骑手口述需求）：{r['transcript'][:500]}"})
        for r in self.db.execute(f"SELECT x.* FROM events x WHERE x.rx_ts>=? AND x.ev='_rollback' AND {seen}", (since, "rollback")):
            out.append({"kind": "rollback", "ref": r["id"], "dev": r["dev"], "ts": r["rx_ts"],
                        "text": f"新固件被回滚：{r['json']}"})
        return sorted(out, key=lambda t: t["ts"])

    # ---------- 熔断 ----------
    def check_breakers(self) -> None:
        if self.state("halted"):
            return
        since = self.since()
        n = self.db.execute("SELECT COUNT(*) FROM events WHERE ev='_rollback' AND rx_ts>=?", (since,)).fetchone()[0]
        if n >= self.a["rollback_limit"]:
            self.halt(f"新固件被回滚 {n} 次（上限 {self.a['rollback_limit']}）")
            return
        for c in self.db.execute(
            "SELECT c.id, c.triggers, o.ts AS ota_ts FROM cycles c JOIN ota_sessions o ON o.sid=c.ota_sid WHERE c.start_ts>=?",
            (since,),
        ).fetchall():
            sigs = {t.get("sig") for t in json.loads(c["triggers"]) if t.get("kind") == "core" and t.get("sig")}
            for sig in sigs:
                k = self.db.execute("SELECT COUNT(*) FROM coredumps WHERE sig=? AND rx_ts>?", (sig, c["ota_ts"])).fetchone()[0]
                if k >= self.a["crash_repeat_limit"]:
                    self.halt(f"崩溃签名 {sig} 在第 {c['id']} 轮修复推送后又出现 {k} 次（上限 {self.a['crash_repeat_limit']}）")
                    return

    # ---------- 后续：推送后设备有没有发 valid ----------
    def followups(self) -> None:
        for c in self.db.execute(
            "SELECT c.id, c.ota_sid, o.last_state, o.ts FROM cycles c JOIN ota_sessions o ON o.sid=c.ota_sid WHERE c.valid='pending'"
        ).fetchall():
            st = c["last_state"]
            res = {"valid": "valid", "rolled_back": "rolled_back", "abort": "abort", "reject": "reject"}.get(st)
            if not res and time.time() - c["ts"] > self.a["valid_wait_s"]:
                res = "timeout"
            if res:
                self.db.execute("UPDATE cycles SET valid=? WHERE id=?", (res, c["id"]))
                self.db.commit()
                word = {"valid": "设备发了 valid，新固件自检通过", "rolled_back": "新固件被回滚",
                        "abort": "设备放弃了这次 OTA", "reject": "设备拒绝了这次 OTA",
                        "timeout": "等了很久没等到 valid"}[res]
                self.write_journal(f"- 第 {c['id']} 轮后续 {time.strftime('%m-%d %H:%M')}：{word}（sid={c['ota_sid']}）")

    # ---------- worktree ----------
    def ensure_worktree(self) -> Path:
        wt, br, repo = Path(self.a["worktree"]), self.a["branch"], self.a["repo"]
        if not (wt / ".git").exists():
            has_branch = subprocess.run(["git", "-C", repo, "rev-parse", "--verify", "--quiet", f"refs/heads/{br}"],
                                        capture_output=True).returncode == 0
            if has_branch:
                git(repo, "worktree", "add", str(wt), br)
            else:
                git(repo, "worktree", "add", "-b", br, str(wt), self.a["base"])
        cur = git(wt, "rev-parse", "--abbrev-ref", "HEAD")
        if cur != br:
            raise RuntimeError(f"worktree {wt} 在分支 {cur}，应为 {br}")
        return wt

    def clean_leftover(self, wt: Path, cid: int) -> str | None:
        """上一轮没提交的改动存成补丁后清掉（只动 autopilot 自己的 worktree，不动分支）。"""
        if not git(wt, "status", "--porcelain"):
            return None
        patch = self.cycle_dir / f"{cid}-leftover.patch"
        diff = subprocess.run(["git", "-C", str(wt), "diff", "HEAD"], capture_output=True, text=True).stdout
        untracked = git(wt, "ls-files", "--others", "--exclude-standard")
        patch.write_text(diff + ("\n# 未跟踪文件：\n" + untracked if untracked else ""), encoding="utf-8")
        git(wt, "checkout", "--", ".")
        git(wt, "clean", "-fd")
        return str(patch)

    def revert_unpushed(self, wt: Path, cid: int, head: str) -> str | None:
        """分支上比上次成功推送多出来的 commit 存成补丁，然后 reset 回去。只在 autopilot 自己的 worktree 和分支上做。"""
        target = self.state("push_base")
        if not target or head == target:
            return None
        if Path(wt).resolve() != Path(self.a["worktree"]).resolve() or Path(wt).resolve() == Path(self.a["repo"]).resolve():
            return None
        if git(wt, "rev-parse", "--abbrev-ref", "HEAD") != self.a["branch"]:
            return None
        if subprocess.run(["git", "-C", str(wt), "merge-base", "--is-ancestor", target, head]).returncode != 0:
            return None
        if git(wt, "status", "--porcelain"):
            self.clean_leftover(wt, cid)
        patch = self.cycle_dir / f"{cid}-rejected.patch"
        patch.write_text(git(wt, "format-patch", "--stdout", f"{target}..{head}") + "\n", encoding="utf-8")
        git(wt, "reset", "-q", "--hard", target)
        return f"没推出去的 commit 已退回到 {target[:12]}（上次成功推送），补丁存为 {patch}"

    # ---------- 一轮 ----------
    def build_prompt(self, cid: int, dev: str, trig: list[dict], wt: Path) -> str:
        tpl = PROMPT_FILE.read_text(encoding="utf-8")
        lines = "\n".join(f"- [{t['kind']}] {t['text']}" for t in trig)
        return (tpl.replace("{{cycle}}", str(cid)).replace("{{device}}", dev).replace("{{triggers}}", lines)
                .replace("{{gate}}", gate_command(self.cfg)).replace("{{worktree}}", str(wt))
                .replace("{{branch}}", self.a["branch"]))

    def claude_argv(self, cid: int, mcp_json: Path) -> list[str]:
        argv = list(self.a["claude_cmd"]) + [
            "-p",
            "--output-format", "json",
            "--permission-mode", "dontAsk",
            "--permission-prompts", "none",
            "--mcp-config", str(mcp_json),
            "--strict-mcp-config",
            "--max-budget-usd", str(self.a["max_budget_usd"]),
        ]
        if self.a["model"]:
            argv += ["--model", self.a["model"]]
        argv += ["--allowedTools", *allowed_tools(self.cfg)]
        return argv

    def run_cycle(self, dev: str, trig: list[dict]) -> int:
        wt = self.ensure_worktree()
        main_before = git(self.a["repo"], "rev-parse", f"refs/heads/{self.a['base']}", check=False)
        cur = self.db.execute(
            "INSERT INTO cycles(start_ts, dev, triggers, status, valid) VALUES(?,?,?,?,?)",
            (time.time(), dev, json.dumps(trig, ensure_ascii=False), "running", "-"),
        )
        cid = cur.lastrowid
        self.db.executemany("INSERT OR IGNORE INTO ap_seen(kind, ref, cycle) VALUES(?,?,?)", [(t["kind"], t["ref"], cid) for t in trig])
        self.db.commit()
        leftover = self.clean_leftover(wt, cid)
        base = git(wt, "rev-parse", "HEAD")
        if not self.state("push_base"):
            self.set_state("push_base", base)  # 启动基线：受保护路径从这里比，被拒的 commit 退回这里
        self.db.execute("UPDATE cycles SET base_commit=? WHERE id=?", (base, cid))
        self.db.commit()

        mcp_json = self.cycle_dir / f"{cid}-mcp.json"
        uv = shutil.which("uv") or "uv"
        mcp_json.write_text(json.dumps({"mcpServers": {"devlink": {
            "command": uv,
            "args": ["run", "--project", str(DEVLINK_DIR), "devlink-mcp", "--config", str(self.cfg.path)],
            "env": {"S3G_DEVLINK_CYCLE": str(cid)},
        }}}, indent=1))
        prompt = self.build_prompt(cid, dev, trig, wt)
        logp = self.cycle_dir / f"{cid}-claude.json"
        argv = self.claude_argv(cid, mcp_json)
        emit("CYCLE", id=cid, dev=dev, triggers=",".join(sorted({t["kind"] for t in trig})))
        log(f"第 {cid} 轮开始，{len(trig)} 个触发，worktree {wt}")
        env = {**os.environ, "S3G_DEVLINK_CONFIG": str(self.cfg.path)}
        rc = -1
        try:
            with open(logp, "w") as lf:
                r = subprocess.run(argv, input=prompt, text=True, cwd=wt, stdout=lf, stderr=subprocess.STDOUT,
                                   timeout=self.a["timeout_s"], env=env)
            rc = r.returncode
        except subprocess.TimeoutExpired:
            rc = -9
        except OSError as e:
            logp.write_text(f"起不来 claude：{e}")
        self.finish(cid, dev, trig, wt, base, main_before, rc, logp, leftover)
        return cid

    def finish(self, cid, dev, trig, wt, base, main_before, rc, logp, leftover) -> None:
        head = git(wt, "rev-parse", "HEAD")
        commits = int(git(wt, "rev-list", "--count", f"{base}..{head}", check=False) or 0)
        files = git(wt, "diff", "--name-only", base, head).splitlines() if commits else []
        subj = git(wt, "log", "-1", "--format=%s", head) if commits else ""
        main_after = git(self.a["repo"], "rev-parse", f"refs/heads/{self.a['base']}", check=False)
        forward = subprocess.run(["git", "-C", str(wt), "merge-base", "--is-ancestor", base, head]).returncode == 0
        dirty = git(wt, "status", "--porcelain", "--untracked-files=no")
        g = self.db.execute("SELECT tests_ok, build_ok FROM gate_runs WHERE commit_sha=? ORDER BY id DESC LIMIT 1", (head,)).fetchone() if commits else None
        c = self.db.execute("SELECT ota_sid FROM cycles WHERE id=?", (cid,)).fetchone()
        sid = c["ota_sid"]
        text = ""
        try:
            text = json.loads(logp.read_text()).get("result", "")
        except (json.JSONDecodeError, OSError, AttributeError):
            text = logp.read_text(errors="replace")[-2000:] if logp.exists() else ""
        m = re.search(r"诊断[:：]\s*(.+)", text)
        diagnosis = (m.group(1).strip() if m else text.strip().splitlines()[0] if text.strip() else "（没有输出）")[:500]
        m2 = re.search(r"结果[:：]\s*(.+)", text, re.S)
        result = re.sub(r"\s+", " ", m2.group(1).strip())[:500] if m2 else ""
        notes = []
        if main_before != main_after:
            self.halt(f"第 {cid} 轮之后 {self.a['base']} 分支变了（{main_before[:12]} → {main_after[:12]}），autopilot 不许碰它")
        if not forward:
            self.halt(f"第 {cid} 轮之后 {self.a['branch']} 不是从 {base[:12]} 前进的")
        if commits > 1:
            notes.append(f"本轮有 {commits} 个 commit（规定 1 个），push_ota 会拒绝")
        if dirty:
            notes.append("留下了未提交的改动，下一轮开始时存补丁后清掉")
        if leftover:
            notes.append(f"上一轮遗留改动已存为 {leftover}")
        if forward and main_before == main_after:
            r = self.revert_unpushed(wt, cid, head)
            if r:
                notes.append(r)
        if rc != 0:
            notes.append(f"claude 退出码 {rc}")
        if sid:
            status = "done"
        elif commits == 0:
            status = "no_change" if rc == 0 else "failed"
        else:
            status = "blocked"
        ota_note = f"sid={sid} 已推送" if sid else "没推送"
        self.db.execute(
            "UPDATE cycles SET end_ts=?, status=?, head_commit=?, commits=?, files=?, diagnosis=?, tests_ok=?, build_ok=?, "
            "ota_note=?, valid=?, claude_rc=?, log_path=? WHERE id=?",
            (time.time(), status, head, commits, json.dumps(files, ensure_ascii=False), diagnosis,
             g["tests_ok"] if g else None, g["build_ok"] if g else None, ota_note, "pending" if sid else "-", rc, str(logp), cid),
        )
        self.db.commit()
        kinds: dict[str, list] = {}
        for t in trig:
            kinds.setdefault(t["kind"], []).append(t)
        trig_s = "；".join(f"{k} ×{len(v)}" + (f"（{v[0]['text'][:80]}）" if v else "") for k, v in kinds.items())
        gate_s = "没跑 gate" if not g else f"测试{'过' if g['tests_ok'] else '不过'}，构建{'过' if g['build_ok'] else '不过'}"
        start = self.db.execute("SELECT start_ts FROM cycles WHERE id=?", (cid,)).fetchone()[0]
        self.write_journal("\n".join([
            f"## 第 {cid} 轮 · {time.strftime('%Y-%m-%d %H:%M', time.localtime(start))} → {time.strftime('%H:%M')} · {dev} · {status}",
            f"- 触发：{trig_s}",
            f"- 诊断：{diagnosis}",
            f"- 结果（claude 自述）：{result or '-'}",
            f"- 改动：{', '.join(files) if files else '无'}",
            f"- commit：{head[:12] + ' ' + subj if commits else '无'}",
            f"- 测试和构建：{gate_s}",
            f"- OTA：{ota_note}",
            f"- 设备：{'等 valid' if sid else '-'}",
            *(f"- 注意：{n}" for n in notes),
            f"- 过程记录：{logp}",
        ]))
        emit("CYCLE_DONE", id=cid, status=status, commit=head[:12] if commits else "", ota=sid or "")

    # ---------- 主循环 ----------
    def step(self) -> int | None:
        """跑一次检查；有触发就跑一轮。返回轮次号。测试直接调它。"""
        self.followups()
        self.check_breakers()
        if self.state("halted"):
            return None
        trig = self.collect()
        if self.a["device"]:
            trig = [t for t in trig if t["dev"] == self.a["device"]]
        if not trig:
            return None
        dev = trig[0]["dev"]
        mine = [t for t in trig if t["dev"] == dev]
        return self.run_cycle(dev, mine)

    def loop(self) -> None:
        warned = False
        while not self.stop:
            try:
                self.step()
            except Exception as e:
                log(f"autopilot 出错：{e!r}")
            h = self.state("halted")
            if h and not warned:
                log(f"autopilot 已熔断：{h}。处理完后 devlink-autopilot --resume")
                warned = True
            time.sleep(self.a["poll_s"])


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="S3-Gate devlink autopilot：事件触发无头 Claude Code 修固件并 OTA")
    ap.add_argument("--config")
    ap.add_argument("--once", action="store_true", help="只检查一次（有触发就跑一轮）然后退出")
    ap.add_argument("--resume", action="store_true", help="解除熔断，只看从现在起的新事件")
    ap.add_argument("--status", action="store_true", help="看熔断状态和最近几轮")
    a = ap.parse_args(argv)
    try:
        cfg = cfgmod.load(a.config)
    except cfgmod.ConfigError as e:
        print(f"配置错误：{e}", file=sys.stderr)
        return 2
    apl = Autopilot(cfg)
    if a.resume:
        apl.set_state("halted", None)
        apl.set_state("since", str(time.time()))
        apl.set_state("push_base", None)  # 人处理过分支了：下一轮开始时的 HEAD 是新基线
        apl.write_journal(f"- {time.strftime('%m-%d %H:%M')} 人工解除熔断，从现在起重新计数")
        print("已解除熔断")
        return 0
    if a.status:
        print(f"熔断：{apl.state('halted') or '没有'}")
        for r in apl.db.execute("SELECT id, status, head_commit, ota_note, valid, diagnosis FROM cycles ORDER BY id DESC LIMIT 5"):
            print(f"第 {r[0]} 轮 {r[1]} {(r[2] or '')[:12]} {r[3]} valid={r[4]} {(r[5] or '')[:80]}")
        return 0
    lockf = open(cfg.home / "autopilot.lock", "w")
    try:
        fcntl.flock(lockf, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        print("已经有一个 autopilot 在跑", file=sys.stderr)
        return 1
    if a.once:
        apl.step()
        return 0
    signal.signal(signal.SIGTERM, lambda *_: setattr(apl, "stop", True))
    apl.loop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
