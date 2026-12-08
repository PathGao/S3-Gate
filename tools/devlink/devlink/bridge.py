"""bridge：常驻，订阅 s3g/+/up 和 s3g/+/app，按协议拆帧写 SQLite。

标准输出只打固定格式的事件行（给 Claude Code 的 Monitor 唤醒用），其余诊断信息走标准错误：

  DEVLINK CONNECTED broker=<host:port>
  DEVLINK MARK dev=<id> id=<N> t=<ms>
  DEVLINK AUTO_MARK dev=<id> why=<原因>
  DEVLINK VOICE dev=<id> id=<N> ms=<时长> status=<done|no_whisper|error:…> text=<转写>
  DEVLINK CRASH dev=<id> cd=<coredumps.id> fw=<sha16> status=<parsed|no_elf|parse_error|incomplete> sig=<签名> top=<摘要>
  DEVLINK OTA dev=<id> st=<recv|ready|applied|retry|abort|selftest_err|reject> pct=<N> reason=<…> sid=<N>
  DEVLINK BOOT dev=<id> reset=<原因> fw=<sha16> ota_state=<…>
  DEVLINK VALID dev=<id> fw=<sha16>
  DEVLINK E2E dev=<id> sid=<N>          （新固件自检要的端到端确认，bridge 已自动回 e2e_ack）
  DEVLINK ROLLBACK dev=<id> fw=<回到的版本> pushed=<被回滚的版本> sid=<N>
  DEVLINK OVERSIZE dev=<id> what=<voice|core> bytes=<声明的长度> limit=<上限>

值里有空格或引号时用 JSON 字符串表示（中文不转义）。
"""

from __future__ import annotations

import argparse
import hashlib
import json
import queue
import re
import signal
import sqlite3
import sys
import threading
import time
from pathlib import Path

import paho.mqtt.client as mqtt
from paho.mqtt.enums import CallbackAPIVersion

from . import config as cfgmod
from . import coredump, media, proto, store


def _fmt(v) -> str:
    s = "" if v is None else str(v)
    if s == "" or any(c in s for c in ' "=\n\t'):
        return json.dumps(s, ensure_ascii=False)
    return s


def emit(kind: str, **kv) -> None:
    line = "DEVLINK " + kind + "".join(f" {k}={_fmt(v)}" for k, v in kv.items())
    print(line, flush=True)


def log(msg: str) -> None:
    print(time.strftime("%H:%M:%S ") + msg, file=sys.stderr, flush=True)


_FN_RE = re.compile(r"^#\d+\s+(?:0x[0-9a-fA-F]+\s+in\s+)?([A-Za-z_][\w:.<>~]*)", re.M)


# 结束帧里 bytes 声明的上限，超了整段丢弃（不按声明分配内存）
VOICE_MAX_BYTES = 30 * 8000 * 5 // 4  # 录音最长 30 秒 × 8000 字节/秒，留 25% 余量
CORE_MAX_BYTES = 256 * 1024  # coredump 分区大小（partitions.csv）
SNAP_MAX_BYTES = 233 * 233 * 3  # 截图最坏情况（固件 dl_snap.h DL_SNAP_CAP(466)）

# OTA 会话到了这些状态就不再被晚到的 ota 事件改
OTA_FINAL = ("valid", "rolled_back")


def _sid(j: dict) -> int | None:
    """事件里的 OTA 会话号：数字或全数字字符串，别的都当没有。"""
    v = j.get("sid")
    if isinstance(v, bool):
        return None
    if isinstance(v, int):
        return v
    if isinstance(v, str) and v.isdigit():
        return int(v)
    return None


def crash_signature(detail: str, n: int = 4) -> str | None:
    """调用栈前 n 帧的函数名做哈希（不含地址，换了构建也能对上）。"""
    fns = _FN_RE.findall(detail or "")[:n]
    if not fns:
        return None
    return hashlib.sha1("|".join(fns).encode()).hexdigest()[:12]


class Bridge:
    def __init__(self, cfg: cfgmod.Config):
        self.cfg = cfg
        cfg.ensure_dirs()
        self.db = store.connect(cfg.db)
        self.jobs: queue.Queue = queue.Queue()
        self.client: mqtt.Client | None = None
        self.stop = threading.Event()
        self.pending_jobs: list = []  # 本条消息提交后才交给后台，免得后台读到没提交的行

    # ---------- MQTT ----------
    def run(self) -> None:
        b = self.cfg.broker
        c = mqtt.Client(
            callback_api_version=CallbackAPIVersion.VERSION2,
            client_id=b.client_id,
            clean_session=False,  # 持久会话：Mac 离线期间的 QoS1 消息留在 broker
            protocol=mqtt.MQTTv311,
        )
        if b.username:
            c.username_pw_set(b.username, b.password)
        if b.ca:
            c.tls_set(ca_certs=str(b.ca))
        c.on_connect = self._on_connect
        c.on_disconnect = lambda *a: log(f"MQTT 断开：{a[3] if len(a) > 3 else a}")
        c.on_message = self._on_message
        c.reconnect_delay_set(1, 30)
        self.client = c
        threading.Thread(target=self._worker, daemon=True).start()
        self._requeue_pending()
        log(f"连接 {b.host}:{b.port}，库 {self.cfg.db}")
        c.connect_async(b.host, b.port, keepalive=30)
        c.loop_start()
        try:
            while not self.stop.is_set():
                self.stop.wait(1)
        finally:
            c.disconnect()
            c.loop_stop()

    def _on_connect(self, client, userdata, flags, reason_code, properties):
        if reason_code.is_failure:
            log(f"broker 拒绝连接：{reason_code}")
            return
        client.subscribe([(proto.SUB_UP, 1), (proto.SUB_APP, 1)])
        emit("CONNECTED", broker=f"{self.cfg.broker.host}:{self.cfg.broker.port}", session=int(flags.session_present))

    def _on_message(self, client, userdata, msg):
        t = proto.split_topic(msg.topic)
        if not t:
            return
        dev, kind = t
        ts = store.now()
        try:
            if kind == "up":
                self.handle_up(dev, msg.payload, ts)
            elif kind == "app":
                self.handle_app(dev, msg.payload, ts)
            self.db.commit()
            for j in self.pending_jobs:
                if j[0] == "e2e_ack":  # 新固件自检的端到端确认：原样带回 sid（docs/devlink.md 第 4 节）
                    self.publish_down(dev, {"op": "e2e_ack", "sid": j[1]})
                    self.db.commit()
                elif j[0] == "cd_ack":  # 转储文件和库都落稳了才让圆屏擦分区
                    self.publish_down(dev, {"op": "cd_ack"})
                    self.db.execute("UPDATE coredumps SET acked=1 WHERE id=?", (j[1],))
                    self.db.commit()
                    self.jobs.put(("core", j[1]))
                else:
                    self.jobs.put(j)
        except Exception as e:  # 一条坏消息不能拖垮 bridge
            self.db.rollback()
            log(f"处理 {msg.topic} 出错：{e!r}")
            self.db.execute(
                "INSERT INTO gaps(dev, rx_ts, type, kind, expected, got, missing) VALUES(?,?,?,?,?,?,?)",
                (dev, ts, "?", "bad", None, None, None),
            )
            self.db.commit()
        finally:
            self.pending_jobs.clear()

    def publish_down(self, dev: str, cmd: dict) -> None:
        payload = json.dumps(cmd, separators=(",", ":"))
        self.client.publish(proto.topic_down(dev), payload, qos=1)
        self.db.execute("INSERT INTO sent(dev, ts, op, json) VALUES(?,?,?,?)", (dev, store.now(), cmd["op"], payload))

    # ---------- 上行帧 ----------
    def handle_app(self, dev: str, payload: bytes, ts: float) -> None:
        j = json.loads(payload.decode("utf-8"))
        last = self.db.execute("SELECT json FROM app_state WHERE dev=? ORDER BY id DESC LIMIT 1", (dev,)).fetchone()
        raw = json.dumps(j, sort_keys=True)
        if last and last[0] == raw:
            return  # 保留消息每次重连都会再来一遍
        self.db.execute(
            "INSERT INTO app_state(dev, rx_ts, online, ble, t, json) VALUES(?,?,?,?,?,?)",
            (dev, ts, j.get("online"), j.get("ble"), j.get("t"), raw),
        )

    def _seq(self, dev: str, f: proto.Frame, boot: int, ts: float) -> tuple[bool, int]:
        """判丢帧、判重复、判重启。返回 (要不要处理这一帧, 处理后的 boot)。

        重启判据：某个 type 的 seq 回到 0（且上一个不是 65535 的正常回绕），而这个 type 在当前 boot 里已经出现过。
        各 type 在一次开机里各自从 0 开始，所以第一个回到 0 的 type 触发 boot+1，其余 type 跟着记到新 boot。
        """
        row = self.db.execute("SELECT last_seq, boot, last_hash FROM seq_state WHERE dev=? AND type=?", (dev, f.type)).fetchone()
        h = hashlib.sha1(f.payload).hexdigest()[:16]
        accept = True
        if row is not None:
            last, sboot, lh = row
            d = proto.seq_delta(last, f.seq)
            # 先判重复：seq 和上一个相同，就是 QoS1 重投或 App 补发。只有 seq=0 且内容不同时才可能是又开了一次机
            # （上次开机这个 type 只发出了 seq=0 就崩了）
            if d == 0 and (f.seq != 0 or lh is None or lh == h):
                accept = False
                log(f"{dev} {f.name} 重复帧 seq={f.seq}，丢弃")
            elif f.seq == 0 and d != 1:
                if sboot == boot:
                    boot = store.bump_boot(self.db, dev)
            elif d > 32768:
                accept = False  # 旧帧
                log(f"{dev} {f.name} 旧帧 seq={f.seq}（上一个 {last}），丢弃")
            elif d > 1:
                self.db.execute(
                    "INSERT INTO gaps(dev, rx_ts, type, kind, expected, got, missing) VALUES(?,?,?,?,?,?,?)",
                    (dev, ts, f.name, "seq", (last + 1) & 0xFFFF, f.seq, d - 1),
                )
                log(f"{dev} {f.name} 丢帧 {d - 1} 个（{(last + 1) & 0xFFFF}..{(f.seq - 1) & 0xFFFF}）")
        if accept:
            self.db.execute(
                "INSERT INTO seq_state(dev, type, last_seq, boot, last_hash) VALUES(?,?,?,?,?) "
                "ON CONFLICT(dev, type) DO UPDATE SET last_seq=excluded.last_seq, boot=excluded.boot, last_hash=excluded.last_hash",
                (dev, f.type, f.seq, boot, h),
            )
        return accept, boot

    def handle_up(self, dev: str, data: bytes, ts: float) -> None:
        f = proto.parse(data)
        boot = store.touch_device(self.db, dev, ts)
        ok, boot = self._seq(dev, f, boot, ts)
        if not ok:
            return
        h = {
            proto.LOG: self.on_log,
            proto.METRIC: self.on_metric,
            proto.EVENT: self.on_event,
            proto.AUDIO: self.on_audio,
            proto.AUDIO_END: self.on_audio_end,
            proto.CORE: self.on_core,
            proto.CORE_END: self.on_core_end,
            proto.SNAP: self.on_snap,
            proto.SNAP_END: self.on_snap_end,
        }[f.type]
        h(dev, f, boot, ts)

    def on_log(self, dev, f, boot, ts):
        first, lost, lines = proto.parse_log(f.payload)
        if lost:
            self.db.execute(
                "INSERT INTO gaps(dev, rx_ts, type, kind, expected, got, missing) VALUES(?,?,?,?,?,?,?)",
                (dev, ts, "LOG", "ring", None, first, lost),
            )
        self.db.executemany(
            "INSERT OR IGNORE INTO logs(dev, rx_ts, seq, boot, line_no, ms, line) VALUES(?,?,?,?,?,?,?)",
            [(dev, ts, f.seq, boot, first + i, ms, s) for i, (ms, s) in enumerate(lines)],
        )

    def on_metric(self, dev, f, boot, ts):
        j = proto.json_payload(f)
        self.db.execute(
            "INSERT INTO metrics(dev, rx_ts, seq, boot, t_ms, fw, json) VALUES(?,?,?,?,?,?,?)",
            (dev, ts, f.seq, boot, j.get("t"), j.get("fw"), json.dumps(j, ensure_ascii=False)),
        )

    def _mark_row(self, dev, mark_id, boot, ts) -> int:
        r = self.db.execute(
            "SELECT id FROM marks WHERE dev=? AND mark_id=? AND boot=? ORDER BY id DESC LIMIT 1", (dev, mark_id, boot)
        ).fetchone()
        if r:
            return r[0]
        cur = self.db.execute("INSERT INTO marks(dev, mark_id, rx_ts, boot) VALUES(?,?,?,?)", (dev, mark_id, ts, boot))
        return cur.lastrowid

    def on_event(self, dev, f, boot, ts):
        j = proto.json_payload(f)
        ev = str(j.get("ev", "?"))
        self.db.execute(
            "INSERT INTO events(dev, rx_ts, seq, boot, ev, json) VALUES(?,?,?,?,?,?)",
            (dev, ts, f.seq, boot, ev, json.dumps(j, ensure_ascii=False)),
        )
        if ev == "mark":
            rid = self._mark_row(dev, j.get("id"), boot, ts)
            self.db.execute("UPDATE marks SET t_ms=? WHERE id=?", (j.get("t"), rid))
            emit("MARK", dev=dev, id=j.get("id"), t=j.get("t"))
        elif ev == "auto_mark":
            emit("AUTO_MARK", dev=dev, id=j.get("id"), why=j.get("why"))
        elif ev == "voice":
            rid = self._mark_row(dev, j.get("id"), boot, ts)
            self.db.execute("UPDATE marks SET voice_bytes=?, voice_ms=? WHERE id=?", (j.get("bytes"), j.get("ms"), rid))
        elif ev == "ota":
            sess = self._session(dev, _sid(j))
            if sess and sess["last_state"] not in OTA_FINAL:
                self.db.execute("UPDATE ota_sessions SET last_state=?, last_ts=? WHERE sid=?", (j.get("st"), ts, sess["sid"]))
            emit("OTA", dev=dev, st=j.get("st"), pct=j.get("pct"), reason=j.get("reason"), sid=sess["sid"] if sess else "")
        elif ev == "reject" and j.get("op") == "ota":
            # 固件拒收这条 ota 命令（签名不对、没存热点……），带 sid
            sess = self._session(dev, _sid(j))
            if sess and sess["last_state"] not in OTA_FINAL:
                self.db.execute("UPDATE ota_sessions SET last_state='reject', last_ts=? WHERE sid=?", (ts, sess["sid"]))
            emit("OTA", dev=dev, st="reject", pct="", reason=j.get("reason"), sid=sess["sid"] if sess else "")
        elif ev == "boot":
            emit("BOOT", dev=dev, reset=j.get("reset"), fw=j.get("fw"), ota_state=j.get("ota_state"))
            self._check_rollback(dev, j, boot, ts)
        elif ev == "e2e":
            # 待验证的新固件在问「回路通不通」：收到就回 e2e_ack，带同一个 sid（没有 sid 的按 0）。
            # 不查会话状态：回不回只取决于这条上行有没有到 Mac，固件自己核 sid、决定收不收
            # 带 pre 的是待切换的固件在问「Mac 在不在」（每 10 秒一条），照样回，但不打 E2E 行，免得刷屏
            sid = _sid(j) or 0
            self.pending_jobs.append(("e2e_ack", sid))
            if not j.get("pre"):
                emit("E2E", dev=dev, sid=sid)
        elif ev == "valid":
            fw = j.get("fw") or self._last_fw(dev)
            sess = self._valid_session(dev, _sid(j), fw)
            if sess:
                self.db.execute("UPDATE ota_sessions SET last_state='valid', last_ts=? WHERE sid=?", (ts, sess["sid"]))
            emit("VALID", dev=dev, fw=fw)

    def _session(self, dev: str, sid: int | None):
        """事件带 sid 就按 sid 找（找不到返回 None），没有才退回这台设备最新的会话。"""
        if sid is not None:
            return self.db.execute(
                "SELECT sid, fw, last_state FROM ota_sessions WHERE dev=? AND sid=?", (dev, sid)
            ).fetchone()
        return self.db.execute(
            "SELECT sid, fw, last_state FROM ota_sessions WHERE dev=? ORDER BY sid DESC LIMIT 1", (dev,)
        ).fetchone()

    def _valid_session(self, dev: str, sid: int | None, fw: str | None):
        """valid 属于哪次 OTA：带 sid 就是它；否则找还没结束、推送的 fw 就是现在跑的 fw 的那次
        （中间 ready/applied 丢了也认）；fw 对不上时退回最新一个 ready/applied 的。"""
        if sid is not None:
            return self._session(dev, sid)
        if fw:
            for s in self.db.execute(
                "SELECT sid, fw FROM ota_sessions WHERE dev=? AND COALESCE(last_state, '') "
                "NOT IN ('valid', 'rolled_back', 'abort', 'reject') ORDER BY sid DESC",
                (dev,),
            ):
                if coredump.fw_match(fw, s["fw"]):
                    return s
        return self.db.execute(
            "SELECT sid FROM ota_sessions WHERE dev=? AND last_state IN ('ready','applied') ORDER BY sid DESC LIMIT 1", (dev,)
        ).fetchone()

    def _last_fw(self, dev) -> str | None:
        r = self.db.execute(
            "SELECT json FROM events WHERE dev=? AND ev='boot' ORDER BY id DESC LIMIT 1", (dev,)
        ).fetchone()
        return json.loads(r[0]).get("fw") if r else None

    def _check_rollback(self, dev, j, boot, ts):
        """回滚判据。会话按 boot 里的 sid 找（OTA 后第一次开机带 sid），没有 sid 才取这台设备最新的会话。
        1. boot 带 rollback 真值，或 ota_state 是 rolled_back / aborted；
        2. 或会话还没结束（带 sid 时任何未结束状态，不带时 ready/applied），而这次开机的 fw 不是推送的那个。
        不是回滚、带 sid 且 fw 就是推送的那个：新固件起来了，会话记 applied（ready/applied 事件丢了也补上）。"""
        sid = _sid(j)
        sess = self._session(dev, sid)
        fw = j.get("fw") or ""
        explicit = bool(j.get("rollback")) or j.get("ota_state") in ("rolled_back", "aborted")
        open_states = ("sent", "recv", "retry", "ready", "applied", "selftest_err") if sid is not None \
            else ("ready", "applied", "selftest_err")
        inferred = bool(sess and sess["last_state"] in open_states and sess["fw"] and fw and not coredump.fw_match(fw, sess["fw"]))
        if not (explicit or inferred):
            if sess and sid is not None and coredump.fw_match(fw, sess["fw"]) \
                    and sess["last_state"] in ("sent", "recv", "retry", "ready"):
                self.db.execute("UPDATE ota_sessions SET last_state='applied', last_ts=? WHERE sid=?", (ts, sess["sid"]))
            return
        pushed = sess["fw"] if sess else None
        if sess:
            self.db.execute("UPDATE ota_sessions SET last_state='rolled_back', last_ts=? WHERE sid=?", (ts, sess["sid"]))
        self.db.execute(
            "INSERT INTO events(dev, rx_ts, seq, boot, ev, json) VALUES(?,?,?,?,?,?)",
            (dev, ts, None, boot, "_rollback",
             json.dumps({"fw": fw, "pushed": pushed, "sid": sess["sid"] if sess else None}, ensure_ascii=False)),
        )
        emit("ROLLBACK", dev=dev, fw=fw, pushed=pushed, sid=sess["sid"] if sess else "")

    def _oversize(self, dev, boot, ts, kind: str, total: int, limit: int, **kv) -> None:
        """结束帧声明的长度超上限：整段丢弃，记一条事件，不按声明分配内存。"""
        j = {"kind": kind, "bytes": total, "limit": limit, **kv}
        self.db.execute(
            "INSERT INTO events(dev, rx_ts, seq, boot, ev, json) VALUES(?,?,?,?,?,?)",
            (dev, ts, None, boot, "_oversize", json.dumps(j, ensure_ascii=False)),
        )
        log(f"{dev} {kind} 声明 {total} 字节，超过上限 {limit}，丢弃")
        emit("OVERSIZE", dev=dev, what=kind, bytes=total, limit=limit)

    # ---------- 语音 ----------
    def on_audio(self, dev, f, boot, ts):
        mark_id, off, data = proto.parse_audio(f.payload)
        if off + len(data) > VOICE_MAX_BYTES:
            log(f"{dev} 语音分块 off={off} 超出上限 {VOICE_MAX_BYTES}，丢弃")
            return
        self.db.execute(
            "INSERT OR REPLACE INTO audio_chunks(dev, mark_id, off, data) VALUES(?,?,?,?)", (dev, mark_id, off, data)
        )

    @staticmethod
    def _assemble(rows, total: int, fill: int) -> tuple[bytes, int]:
        buf = bytearray([fill]) * total
        have = bytearray(total)
        for off, data in rows:
            end = min(off + len(data), total)
            if off >= total:
                continue
            buf[off:end] = data[: end - off]
            have[off:end] = b"\x01" * (end - off)
        return bytes(buf), total - sum(have)

    def on_audio_end(self, dev, f, boot, ts):
        j = proto.json_payload(f)
        mark_id, total = j.get("id"), int(j.get("bytes", 0))
        if not 0 <= total <= VOICE_MAX_BYTES:
            self.db.execute("DELETE FROM audio_chunks WHERE dev=? AND mark_id=?", (dev, mark_id))
            self._oversize(dev, boot, ts, "voice", total, VOICE_MAX_BYTES, id=mark_id)
            return
        if j.get("fmt", "ulaw") != "ulaw" or int(j.get("rate", 8000)) != 8000:
            log(f"{dev} 语音格式不认识：{j}，按 μ-law 8 kHz 硬解")
        rows = self.db.execute(
            "SELECT off, data FROM audio_chunks WHERE dev=? AND mark_id=? ORDER BY off", (dev, mark_id)
        ).fetchall()
        buf, missing = self._assemble(rows, total, media.ULAW_SILENCE)
        rid = self._mark_row(dev, mark_id, boot, ts)
        wav = self.cfg.audio_dir / f"{dev}-{time.strftime('%Y%m%d-%H%M%S', time.localtime(ts))}-m{mark_id}.wav"
        dur = media.ulaw_to_wav16k(buf, wav)
        if missing:
            self.db.execute(
                "INSERT INTO gaps(dev, rx_ts, type, kind, expected, got, missing) VALUES(?,?,?,?,?,?,?)",
                (dev, ts, "AUDIO", "audio", total, total - missing, missing),
            )
        self.db.execute(
            "UPDATE marks SET voice_bytes=?, voice_ms=?, wav_path=?, audio_missing=?, transcript_status='pending' WHERE id=?",
            (total, dur, str(wav), missing, rid),
        )
        self.db.execute("DELETE FROM audio_chunks WHERE dev=? AND mark_id=?", (dev, mark_id))
        self.pending_jobs.append(("voice", rid))

    # ---------- 截屏 ----------
    def on_snap(self, dev, f, boot, ts):
        sid, off, data = proto.parse_snap(f.payload)
        if off + len(data) > SNAP_MAX_BYTES:
            log(f"{dev} 截图分块 off={off} 超出上限 {SNAP_MAX_BYTES}，丢弃")
            return
        self.db.execute(
            "INSERT OR REPLACE INTO snap_chunks(dev, snap_id, off, data) VALUES(?,?,?,?)", (dev, sid, off, data)
        )

    def on_snap_end(self, dev, f, boot, ts):
        j = proto.json_payload(f)
        sid, total = j.get("id"), int(j.get("bytes", 0))
        w, h = int(j.get("w", 0)), int(j.get("h", 0))
        if not 0 <= total <= SNAP_MAX_BYTES or not (0 < w <= 1024 and 0 < h <= 1024) or j.get("fmt") != "rle565":
            self.db.execute("DELETE FROM snap_chunks WHERE dev=? AND snap_id=?", (dev, sid))
            self._oversize(dev, boot, ts, "snap", total, SNAP_MAX_BYTES, id=sid, w=w, h=h, fmt=j.get("fmt"))
            return
        rows = self.db.execute(
            "SELECT off, data FROM snap_chunks WHERE dev=? AND snap_id=? ORDER BY off", (dev, sid)
        ).fetchall()
        buf, missing = self._assemble(rows, total, 0)
        path = self.cfg.home / "snaps" / f"{dev}-{time.strftime('%Y%m%d-%H%M%S', time.localtime(ts))}-s{sid}.png"
        media.snap_to_png(buf, w, h, path)
        if missing:
            self.db.execute(
                "INSERT INTO gaps(dev, rx_ts, type, kind, expected, got, missing) VALUES(?,?,?,?,?,?,?)",
                (dev, ts, "SNAP", "snap", total, total - missing, missing),
            )
        self.db.execute(
            "INSERT INTO snaps(dev, snap_id, rx_ts, boot, bytes, missing, w, h, path) VALUES(?,?,?,?,?,?,?,?,?)",
            (dev, sid, ts, boot, total, missing, w, h, str(path)),
        )
        self.db.execute("DELETE FROM snap_chunks WHERE dev=? AND snap_id=?", (dev, sid))
        emit("SNAP", dev=dev, id=sid, missing=missing, path=str(path))

    # ---------- 崩溃转储 ----------
    def on_core(self, dev, f, boot, ts):
        off, data = proto.parse_core(f.payload)
        if off + len(data) > CORE_MAX_BYTES:
            log(f"{dev} 转储分块 off={off} 超出上限 {CORE_MAX_BYTES}，丢弃")
            return
        self.db.execute("INSERT OR REPLACE INTO core_chunks(dev, off, data) VALUES(?,?,?)", (dev, off, data))

    def on_core_end(self, dev, f, boot, ts):
        j = proto.json_payload(f)
        total, fw = int(j.get("bytes", 0)), str(j.get("fw") or "")
        if not 0 <= total <= CORE_MAX_BYTES:
            # 不回 cd_ack：声明的长度本身就不对，留着分区等人看
            self.db.execute("DELETE FROM core_chunks WHERE dev=?", (dev,))
            self._oversize(dev, boot, ts, "core", total, CORE_MAX_BYTES, fw=fw)
            return
        rows = self.db.execute("SELECT off, data FROM core_chunks WHERE dev=? ORDER BY off", (dev,)).fetchall()
        buf, missing = self._assemble(rows, total, 0)
        # CORE_END 的 fw 是上传时正在跑的固件，OTA 刚换过就不是崩溃时那个；转储里自带崩溃时的 sha，读得到就用它
        dfw = coredump.dump_fw(buf)
        if dfw and fw and not coredump.fw_match(dfw, fw):
            log(f"{dev} 转储来自 fw {dfw}，上传时运行的是 {fw}：按转储里的找 ELF")
        fw = dfw or fw
        path = self.cfg.core_dir / f"{dev}-{time.strftime('%Y%m%d-%H%M%S', time.localtime(ts))}.core"
        path.write_bytes(buf)
        self.db.execute("DELETE FROM core_chunks WHERE dev=?", (dev,))
        status = "incomplete" if missing else "pending"
        cur = self.db.execute(
            "INSERT INTO coredumps(dev, rx_ts, bytes, missing, fw, path, status) VALUES(?,?,?,?,?,?,?)",
            (dev, ts, total, missing, fw, str(path), status),
        )
        cid = cur.lastrowid
        if missing:
            # 不回 cd_ack：圆屏留着转储，可以手动重发或另想办法取
            self.db.execute(
                "INSERT INTO gaps(dev, rx_ts, type, kind, expected, got, missing) VALUES(?,?,?,?,?,?,?)",
                (dev, ts, "CORE", "core", total, total - missing, missing),
            )
            self.db.execute("UPDATE coredumps SET summary=? WHERE id=?", (f"缺 {missing}/{total} 字节，未回 cd_ack", cid))
            emit("CRASH", dev=dev, cd=cid, fw=fw, status="incomplete", sig="", top=f"缺 {missing}/{total} 字节")
            return
        # 提交后回 cd_ack 再解析；解析失败也能事后用 coredumps(reparse=True) 重来
        self.pending_jobs.append(("cd_ack", cid))

    # ---------- 后台：转写、解析 ----------
    def _requeue_pending(self) -> None:
        for (rid,) in self.db.execute("SELECT id FROM marks WHERE transcript_status='pending'"):
            self.jobs.put(("voice", rid))
        for (cid,) in self.db.execute("SELECT id FROM coredumps WHERE status='pending'"):
            self.jobs.put(("core", cid))

    def _worker(self) -> None:
        db = store.connect(self.cfg.db)
        while True:
            kind, rid = self.jobs.get()
            try:
                if kind == "voice":
                    self._do_voice(db, rid)
                else:
                    process_core(self.cfg, db, rid)
            except Exception as e:
                log(f"后台任务 {kind} {rid} 出错：{e!r}")

    def _do_voice(self, db: sqlite3.Connection, rid: int) -> None:
        r = db.execute("SELECT dev, mark_id, wav_path, voice_ms FROM marks WHERE id=?", (rid,)).fetchone()
        if not r:
            return
        st, text = media.transcribe(Path(r["wav_path"]), self.cfg.whisper_cli, self.cfg.whisper_model, self.cfg.whisper_lang)
        db.execute("UPDATE marks SET transcript=?, transcript_status=? WHERE id=?", (text, st, rid))
        db.commit()
        emit("VOICE", dev=r["dev"], id=r["mark_id"], ms=r["voice_ms"], status=st, text=text)


def process_core(cfg: cfgmod.Config, db: sqlite3.Connection, cid: int, quiet: bool = False) -> tuple[str, str]:
    """解析一条转储并写回。bridge 后台和 mcp 的 coredumps(reparse=…) 共用。"""
    r = db.execute("SELECT dev, path, fw FROM coredumps WHERE id=?", (cid,)).fetchone()
    status, summary, detail = coredump.parse(cfg, db, Path(r["path"]), r["fw"])
    sig = crash_signature(detail) if status == "parsed" else None
    db.execute("UPDATE coredumps SET status=?, summary=?, detail=?, sig=? WHERE id=?", (status, summary, detail, sig, cid))
    db.commit()
    if not quiet:
        emit("CRASH", dev=r["dev"], cd=cid, fw=r["fw"], status=status, sig=sig or "", top=summary[:200])
    return status, summary


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="S3-Gate devlink bridge：MQTT → SQLite，事件行打到标准输出")
    ap.add_argument("--config", help="默认 ~/.s3gate-devlink/config.toml")
    a = ap.parse_args(argv)
    try:
        cfg = cfgmod.load(a.config)
    except cfgmod.ConfigError as e:
        print(f"配置错误：{e}", file=sys.stderr)
        return 2
    br = Bridge(cfg)
    signal.signal(signal.SIGTERM, lambda *_: br.stop.set())
    signal.signal(signal.SIGINT, lambda *_: br.stop.set())
    br.run()
    return 0


if __name__ == "__main__":
    sys.exit(main())
