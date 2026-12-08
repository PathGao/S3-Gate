"""崩溃转储解析：按 fw（ELF sha256 前 16 位）找已登记的 ELF，调 ESP-IDF 的 esp_coredump。

转储文件是 coredump 分区里的原始数据（ESP-IDF 5.5 core_dump_flash.c 的格式：24 字节头 + ELF + CRC32），
按 esp_coredump 的 raw 格式交给它。

esp_coredump 装在 ESP-IDF 的 Python 环境里，不在本项目的 uv 环境里，所以用子进程跑那个 python。
没配置时按 S3-Gate 借用的 DivelinkOS 工具链位置去找（和 tools/idf.sh 一致）。
"""

from __future__ import annotations

import glob
import hashlib
import os
import re
import sqlite3
import subprocess
from pathlib import Path

from .config import Config

def _idf_cache() -> Path:
    """同 tools/idf.sh：RD_IDF_HOME 优先，其次仓库旁边的 DivelinkOS/.cache。"""
    if os.environ.get("RD_IDF_HOME"):
        return Path(os.environ["RD_IDF_HOME"]).expanduser()
    repo = Path(__file__).resolve().parents[3]
    cand = repo.parent / "DivelinkOS" / ".cache"
    if cand.exists():
        return cand
    return Path("~/Documents/Code_Projects/DivelinkOS/.cache").expanduser()


IDF_CACHE = _idf_cache()


def elf_sha256(p: Path) -> str:
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def find_python(cfg: Config) -> Path | None:
    if cfg.coredump_python:
        return cfg.coredump_python if cfg.coredump_python.exists() else None
    for p in sorted(glob.glob(str(IDF_CACHE / "idf-tools/python_env/*/bin/python"))):
        return Path(p)
    return None


def find_gdb(cfg: Config) -> Path | None:
    if cfg.coredump_gdb:
        return cfg.coredump_gdb if cfg.coredump_gdb.exists() else None
    name = f"xtensa-{cfg.coredump_chip}-elf-gdb"
    hits = sorted(glob.glob(str(IDF_CACHE / f"idf-tools/tools/xtensa-esp-elf-gdb/*/xtensa-esp-elf-gdb/bin/{name}")))
    return Path(hits[-1]) if hits else None


def lookup_elf(conn: sqlite3.Connection, fw: str) -> Path | None:
    if not fw:
        return None
    row = conn.execute("SELECT path FROM elfs WHERE sha16=?", (fw[:16].lower(),)).fetchone()
    if row and Path(row[0]).exists():
        return Path(row[0])
    return None


def parse(cfg: Config, conn: sqlite3.Connection, core_path: Path, fw: str) -> tuple[str, str, str]:
    """返回 (status, summary, detail)。status：parsed / no_elf / parse_error。"""
    elf = lookup_elf(conn, fw)
    if not elf:
        known = [r[0] for r in conn.execute("SELECT sha16 FROM elfs ORDER BY reg_ts DESC LIMIT 5")]
        return (
            "no_elf",
            f"找不到 fw={fw or '(空)'} 的 ELF；已登记 {len(known)} 个" + (f"（最近：{', '.join(known)}）" if known else ""),
            "push_ota 会自动登记 ELF。手动登记：devlink-mcp 的 push_ota 走过一次，或把对应构建的 ELF 放进 elf 目录后重跑 coredumps(reparse=id)。",
        )
    py = find_python(cfg)
    if not py:
        return "parse_error", "找不到能跑 esp_coredump 的 python，配置 [coredump] python", ""
    # 固件上传的是 esp_core_dump_image_get 给出的整段分区数据（core_dump_header_t + ELF + 校验），
    # 不是裸 ELF：用 raw，让 esp_coredump 自己剥头、核校验、取出里面的 ELF
    cmd = [str(py), "-m", "esp_coredump", "--chip", cfg.coredump_chip, "info_corefile",
           "--core", str(core_path), "--core-format", "raw"]
    gdb = find_gdb(cfg)
    if gdb:
        cmd += ["--gdb", str(gdb)]
    cmd.append(str(elf))
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
    except subprocess.TimeoutExpired:
        return "parse_error", "esp_coredump 超时（120 秒）", ""
    out = (r.stdout or "") + ("\n" + r.stderr if r.stderr else "")
    if r.returncode != 0:
        tail = "\n".join(out.strip().splitlines()[-6:])
        return "parse_error", f"esp_coredump 退出码 {r.returncode}：{tail[-300:]}", out[-20000:]
    return "parsed", summarize(out), out[-20000:]


_FRAME_RE = re.compile(r"^#\d+\s+.*", re.M)


def summarize(out: str) -> str:
    """从 info_corefile 输出里摘崩溃原因和崩溃任务的前几帧调用栈。"""
    reason = ""
    m = re.search(r"Crashed task.*|exccause.*|Guru Meditation.*|abort\(\).*", out)
    if m:
        reason = m.group(0).strip()
    frames = _FRAME_RE.findall(out)[:6]
    parts = [reason] if reason else []
    parts += [f.strip()[:160] for f in frames]
    return " | ".join(parts) if parts else out.strip()[:300]
