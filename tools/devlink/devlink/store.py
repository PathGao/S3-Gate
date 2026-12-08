"""SQLite 表结构和读写。bridge 写，mcp 读（push_ota/send 也写少量行）。

所有时间列：rx_ts = Mac 收到的 unix 秒（浮点）；t_ms / ms = 圆屏开机毫秒。
boot = bridge 给每台设备数的开机序号，收到一次 EVENT boot 加 1，用来把开机毫秒对上同一次开机。
"""

from __future__ import annotations

import sqlite3
import time
from pathlib import Path

SCHEMA = """
PRAGMA journal_mode=WAL;
CREATE TABLE IF NOT EXISTS devices(
  dev TEXT PRIMARY KEY,
  first_rx REAL, last_rx REAL,
  boot INTEGER NOT NULL DEFAULT 0
);
-- 每种 type 最近一个 seq、它所在的 boot、payload 的哈希（区分重投的 seq=0 和新开机的 seq=0），
-- 重启 bridge 后接着判丢帧和判重启
CREATE TABLE IF NOT EXISTS seq_state(
  dev TEXT, type INTEGER, last_seq INTEGER, boot INTEGER, last_hash TEXT, PRIMARY KEY(dev, type)
);
-- kind=seq：帧 seq 跳号；kind=ring：圆屏环形缓冲覆盖（#L 行里的 lost）；
-- kind=audio/core：拼装时缺的字节数；kind=bad：解析不了的帧
CREATE TABLE IF NOT EXISTS gaps(
  id INTEGER PRIMARY KEY, dev TEXT, rx_ts REAL, type TEXT, kind TEXT,
  expected INTEGER, got INTEGER, missing INTEGER
);
CREATE TABLE IF NOT EXISTS logs(
  id INTEGER PRIMARY KEY, dev TEXT, rx_ts REAL, seq INTEGER, boot INTEGER,
  line_no INTEGER, ms INTEGER, line TEXT
);
CREATE INDEX IF NOT EXISTS logs_dev_rx ON logs(dev, rx_ts);
CREATE INDEX IF NOT EXISTS logs_dev_boot_ms ON logs(dev, boot, ms);
-- 同一次开机里同一行日志（line_no = #L 的 first_seq 往后数）只存一次：标记时补发前 60 秒不重复入库
CREATE UNIQUE INDEX IF NOT EXISTS logs_uniq ON logs(dev, boot, line_no);
CREATE TABLE IF NOT EXISTS metrics(
  id INTEGER PRIMARY KEY, dev TEXT, rx_ts REAL, seq INTEGER, boot INTEGER,
  t_ms INTEGER, fw TEXT, json TEXT
);
CREATE INDEX IF NOT EXISTS metrics_dev_rx ON metrics(dev, rx_ts);
CREATE TABLE IF NOT EXISTS events(
  id INTEGER PRIMARY KEY, dev TEXT, rx_ts REAL, seq INTEGER, boot INTEGER,
  ev TEXT, json TEXT
);
CREATE INDEX IF NOT EXISTS events_dev_rx ON events(dev, rx_ts);
-- 一行一个标记。语音标记也在这里（voice_* 列）
CREATE TABLE IF NOT EXISTS marks(
  id INTEGER PRIMARY KEY, dev TEXT, mark_id INTEGER, rx_ts REAL, boot INTEGER,
  t_ms INTEGER, voice_bytes INTEGER, voice_ms INTEGER,
  wav_path TEXT, audio_missing INTEGER,
  transcript TEXT, transcript_status TEXT  -- pending / done / no_whisper / error:...
);
CREATE INDEX IF NOT EXISTS marks_dev_mark ON marks(dev, mark_id);
-- AUDIO、CORE 分块先落库，*_END 到了再拼，bridge 中途重启不丢
CREATE TABLE IF NOT EXISTS audio_chunks(dev TEXT, mark_id INTEGER, off INTEGER, data BLOB,
  PRIMARY KEY(dev, mark_id, off));
CREATE TABLE IF NOT EXISTS snap_chunks(dev TEXT, snap_id INTEGER, off INTEGER, data BLOB,
  PRIMARY KEY(dev, snap_id, off));
-- 截屏：自动标记时和 snap 命令各一张。snap_id 和标记编号共用计数器（自动标记的截图 snap_id = 标记编号）
CREATE TABLE IF NOT EXISTS snaps(
  id INTEGER PRIMARY KEY, dev TEXT, snap_id INTEGER, rx_ts REAL, boot INTEGER,
  bytes INTEGER, missing INTEGER, w INTEGER, h INTEGER, path TEXT
);
CREATE TABLE IF NOT EXISTS core_chunks(dev TEXT, off INTEGER, data BLOB, PRIMARY KEY(dev, off));
CREATE TABLE IF NOT EXISTS coredumps(
  id INTEGER PRIMARY KEY, dev TEXT, rx_ts REAL, bytes INTEGER, missing INTEGER,
  fw TEXT, path TEXT, status TEXT,  -- pending / parsed / no_elf / parse_error / incomplete
  summary TEXT, detail TEXT, acked INTEGER DEFAULT 0,
  sig TEXT  -- 调用栈前几帧函数名的哈希，熔断用
);
CREATE TABLE IF NOT EXISTS app_state(
  id INTEGER PRIMARY KEY, dev TEXT, rx_ts REAL, online INTEGER, ble INTEGER, t INTEGER, json TEXT
);
-- push_ota 登记的 ELF，sha16 = ELF 文件 sha256 前 16 位。固件报的 fw 只有前 9 位（CONFIG_APP_RETRIEVE_LEN_ELF_SHA），按较短的比前缀（coredump.fw_match）
CREATE TABLE IF NOT EXISTS elfs(
  sha16 TEXT PRIMARY KEY, elf_sha256 TEXT, path TEXT, bin_sha256 TEXT, src TEXT, reg_ts REAL
);
CREATE TABLE IF NOT EXISTS ota_sessions(
  sid INTEGER PRIMARY KEY, dev TEXT, ts REAL, url TEXT, size INTEGER, sha256 TEXT,
  fw TEXT, last_state TEXT, last_ts REAL,
  commit_sha TEXT, cycle INTEGER  -- cycle：autopilot 的轮次号，人手推送为空
);
-- devlink-gate 的记录：某个 commit 的主机测试和构建结果。push_ota 只认这里
CREATE TABLE IF NOT EXISTS gate_runs(
  id INTEGER PRIMARY KEY, ts REAL, repo TEXT, commit_sha TEXT, commit_ts REAL,
  tests_ok INTEGER, build_ok INTEGER, bin_sha256 TEXT, elf_sha16 TEXT, log_path TEXT
);
-- autopilot
CREATE TABLE IF NOT EXISTS cycles(
  id INTEGER PRIMARY KEY, start_ts REAL, end_ts REAL, dev TEXT,
  triggers TEXT,       -- JSON 列表
  status TEXT,         -- running / done / no_change / failed / blocked
  base_commit TEXT, head_commit TEXT, commits INTEGER, files TEXT,
  diagnosis TEXT, tests_ok INTEGER, build_ok INTEGER,
  ota_sid INTEGER, ota_note TEXT, valid TEXT,   -- valid：pending / valid / rolled_back / -
  claude_rc INTEGER, log_path TEXT
);
CREATE TABLE IF NOT EXISTS ap_seen(kind TEXT, ref INTEGER, cycle INTEGER, PRIMARY KEY(kind, ref));
CREATE TABLE IF NOT EXISTS ap_state(k TEXT PRIMARY KEY, v TEXT);
CREATE TABLE IF NOT EXISTS sent(
  id INTEGER PRIMARY KEY, dev TEXT, ts REAL, op TEXT, json TEXT
);
"""


def connect(path: Path, readonly: bool = False) -> sqlite3.Connection:
    path.parent.mkdir(parents=True, exist_ok=True)
    if readonly and path.exists():
        conn = sqlite3.connect(f"file:{path}?mode=ro", uri=True, timeout=10, check_same_thread=False)
    else:
        conn = sqlite3.connect(path, timeout=10, check_same_thread=False)  # bridge 在主线程建连接、在 paho 线程用，同一时刻只有一个线程碰
        conn.executescript(SCHEMA)
        _migrate(conn)
    conn.row_factory = sqlite3.Row
    return conn


def _migrate(conn: sqlite3.Connection) -> None:
    """老库补列。"""
    cols = {r[1] for r in conn.execute("PRAGMA table_info(seq_state)")}
    if "last_hash" not in cols:
        conn.execute("ALTER TABLE seq_state ADD COLUMN last_hash TEXT")
        conn.commit()


def now() -> float:
    return time.time()


def touch_device(conn: sqlite3.Connection, dev: str, ts: float) -> int:
    """登记设备、更新 last_rx，返回当前 boot 序号。"""
    conn.execute(
        "INSERT INTO devices(dev, first_rx, last_rx, boot) VALUES(?,?,?,0) "
        "ON CONFLICT(dev) DO UPDATE SET last_rx=excluded.last_rx",
        (dev, ts, ts),
    )
    return conn.execute("SELECT boot FROM devices WHERE dev=?", (dev,)).fetchone()[0]


def bump_boot(conn: sqlite3.Connection, dev: str) -> int:
    conn.execute("UPDATE devices SET boot=boot+1 WHERE dev=?", (dev,))
    return conn.execute("SELECT boot FROM devices WHERE dev=?", (dev,)).fetchone()[0]


def known_devices(conn: sqlite3.Connection) -> list[str]:
    rows = conn.execute(
        "SELECT dev FROM devices UNION SELECT dev FROM app_state ORDER BY 1"
    ).fetchall()
    return [r[0] for r in rows]
