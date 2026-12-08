"""devlink-gate：对当前 commit 跑主机测试和固件构建，结果记进 gate_runs。push_ota 只认这里的记录。

在要推送的仓库（或 worktree）根目录下跑：
  uv run --project <tools/devlink 的绝对路径> devlink-gate
退出码 0 = 测试和构建都过。工作区有未提交改动时直接拒绝（构建出来的 bin 对不上任何 commit）。
构建过了还要看实际生效的配置（<build>/config/sdkconfig.h）：回滚和 flash 崩溃转储必须开着，
沿用旧 sdkconfig 构建出来的、关了回滚的固件一旦启动即崩，就只能 USB 救。
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import time
from pathlib import Path

from . import config as cfgmod
from . import store

DEVLINK_DIR = Path(__file__).resolve().parents[1]
DEFAULT_TEST_CMD = f"bash {DEVLINK_DIR / 'autopilot' / 'host_tests.sh'}"
DEFAULT_BUILD_CMD = "tools/idf-devlink.sh build"   # 个人版（开 devlink），产物在 build-devlink/
# 构建产物里必须是 1 的配置
REQUIRED_CONFIG = ["CONFIG_DEVLINK", "CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE", "CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH"]


def git(repo: Path, *args: str) -> str:
    r = subprocess.run(["git", "-C", str(repo), *args], capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError(f"git {' '.join(args)} 失败：{r.stderr.strip()}")
    return r.stdout.strip()


def sha256_file(p: Path) -> str:
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def find_artifacts(build_dir: Path) -> tuple[Path, Path]:
    """优先读 ESP-IDF 的 project_description.json；没有就找唯一一对同名 .bin/.elf。"""
    desc = build_dir / "project_description.json"
    if desc.exists():
        d = json.loads(desc.read_text())
        b, e = build_dir / d["app_bin"], build_dir / d["app_elf"]
        if b.exists() and e.exists():
            return b, e
    pairs = [(e.with_suffix(".bin"), e) for e in build_dir.glob("*.elf") if e.with_suffix(".bin").exists()]
    if len(pairs) != 1:
        raise FileNotFoundError(f"{build_dir} 里找不到唯一一对 <项目>.bin/<项目>.elf（找到 {len(pairs)} 对）")
    return pairs[0]


def check_config(build_dir: Path) -> str | None:
    """读构建生成的 sdkconfig.h，REQUIRED_CONFIG 都是 1 返回 None，否则返回原因。"""
    h = build_dir / "config" / "sdkconfig.h"
    if not h.exists():
        return f"没有 {h}，核对不了回滚和崩溃转储配置"
    txt = h.read_text(errors="replace")
    off = [k for k in REQUIRED_CONFIG if not re.search(rf"^#define {k} 1\s*$", txt, re.M)]
    if off:
        return f"实际生效的配置没开 {', '.join(off)}（sdkconfig 沿用了旧值？删掉 sdkconfig 或 build 重新构建）"
    return None


def gate_cfg(cfg: cfgmod.Config) -> dict:
    g = cfg.extra.get("gate", {})
    return {
        "test_cmd": g.get("test_cmd", DEFAULT_TEST_CMD),
        "build_cmd": g.get("build_cmd", DEFAULT_BUILD_CMD),
        "build_dir": g.get("build_dir", "build-devlink"),
        "timeout_s": int(g.get("timeout_s", 1800)),
    }


def run_gate(cfg: cfgmod.Config, repo: Path) -> dict:
    g = gate_cfg(cfg)
    repo = Path(git(repo, "rev-parse", "--show-toplevel"))
    dirty = git(repo, "status", "--porcelain", "--untracked-files=no")
    if dirty:
        return {"ok": False, "error": "工作区有未提交的改动，先 commit 再跑 gate：\n" + dirty[:500]}
    sha = git(repo, "rev-parse", "HEAD")
    cts = float(git(repo, "log", "-1", "--format=%ct"))
    logdir = cfg.home / "gate"
    logdir.mkdir(parents=True, exist_ok=True)
    logp = logdir / f"{sha[:12]}-{int(time.time())}.log"
    res = {"commit": sha, "tests_ok": False, "build_ok": False, "bin_sha256": None, "elf_sha16": None, "log": str(logp)}
    with open(logp, "w") as lf:
        for key, cmd in (("tests_ok", g["test_cmd"]), ("build_ok", g["build_cmd"])):
            lf.write(f"$ {cmd}\n")
            lf.flush()
            try:
                r = subprocess.run(cmd, shell=True, cwd=repo, stdout=lf, stderr=subprocess.STDOUT, timeout=g["timeout_s"])
                res[key] = r.returncode == 0
            except subprocess.TimeoutExpired:
                lf.write("超时\n")
            lf.write(f"# {key}={res[key]}\n")
            if not res[key]:
                break
    if res["build_ok"]:
        try:
            b, e = find_artifacts(repo / g["build_dir"])
            res["bin_sha256"] = sha256_file(b)
            res["elf_sha16"] = sha256_file(e)[:16]
        except FileNotFoundError as ex:
            res["build_ok"] = False
            res["error"] = str(ex)
        bad = check_config(repo / g["build_dir"]) if res["build_ok"] else None
        if bad:
            res["build_ok"] = False
            res["error"] = bad
            with open(logp, "a") as lf:
                lf.write(f"# 配置核对不过：{bad}\n")
    db = store.connect(cfg.db)
    db.execute(
        "INSERT INTO gate_runs(ts, repo, commit_sha, commit_ts, tests_ok, build_ok, bin_sha256, elf_sha16, log_path) "
        "VALUES(?,?,?,?,?,?,?,?,?)",
        (time.time(), str(repo), sha, cts, int(res["tests_ok"]), int(res["build_ok"]), res["bin_sha256"],
         res["elf_sha16"], str(logp)),
    )
    db.commit()
    res["ok"] = res["tests_ok"] and res["build_ok"]
    return res


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="跑主机测试和构建，记进 devlink 库，push_ota 只认通过的记录")
    ap.add_argument("--config")
    ap.add_argument("--repo", default=".")
    a = ap.parse_args(argv)
    try:
        cfg = cfgmod.load(a.config)
    except cfgmod.ConfigError as e:
        print(f"配置错误：{e}", file=sys.stderr)
        return 2
    try:
        r = run_gate(cfg, Path(a.repo).resolve())
    except RuntimeError as e:
        print(f"gate 失败：{e}", file=sys.stderr)
        return 2
    if r.get("error") and "commit" not in r:
        print(f"gate 拒绝：{r['error']}")
        return 1
    tail = ""
    if not r["ok"]:
        try:
            tail = "\n" + "\n".join(Path(r["log"]).read_text(errors="replace").splitlines()[-15:])
        except OSError:
            pass
    print(
        f"gate {'通过' if r['ok'] else '不通过'} commit={r['commit'][:12]} 测试={'过' if r['tests_ok'] else '不过'} "
        f"构建={'过' if r['build_ok'] else '不过或没跑'} 日志={r['log']}" + (f" {r.get('error')}" if r.get("error") else "") + tail
    )
    return 0 if r["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
