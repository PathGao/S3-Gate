"""sim：圆屏 + 安卓 App 的模拟器。按 docs/devlink.md 往 s3g/<id>/up 发帧，订阅 down 回 ack，处理 ota 命令。

命令行：
  devlink-sim --id SIM1 demo             # 发一遍各类帧（日志、指标、标记、语音、崩溃转储），然后留着回命令
  devlink-sim --id SIM1 serve --for 600  # 只在线回命令
测试里直接 import Sim 用。
"""

from __future__ import annotations

import argparse
import hashlib
import hmac
import json
import struct
import zlib
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
from pathlib import Path

import paho.mqtt.client as mqtt
from paho.mqtt.enums import CallbackAPIVersion

from . import config as cfgmod
from . import proto


def make_voice(text: str, voice: str = "Tingting") -> bytes:
    """用 macOS say 合成中文，ffmpeg 转成 8 kHz 单声道 μ-law 原始字节。"""
    with tempfile.TemporaryDirectory() as d:
        aiff, ul = Path(d) / "v.aiff", Path(d) / "v.ul"
        subprocess.run(["say", "-v", voice, "-o", str(aiff), text], check=True)
        subprocess.run(
            ["ffmpeg", "-loglevel", "error", "-y", "-i", str(aiff), "-ar", "8000", "-ac", "1", "-f", "mulaw", str(ul)],
            check=True,
        )
        return ul.read_bytes()


def flash_core(elf: bytes, chip: int = 9, chip_rev: int = 0) -> bytes:
    """按 ESP-IDF 5.5.2 core_dump_flash.c 的格式把 ELF 转储包成 coredump 分区里的样子（esp_core_dump_image_get 给出的那段）：
    core_dump_header_t（data_len, version, tasks_num, tcb_sz, mem_segs_num, chip_rev，各 u32 LE）+ ELF + 补到 4 字节对齐 + CRC32。
    data_len 是整段长度；version 低 16 位 0x0102（ELF + CRC32，CONFIG_ESP_COREDUMP_CHECKSUM_CRC32 默认），
    高 16 位是芯片号（COREDUMP_VERSION_MAKE，ESP32-S3 = 9）。CRC32 覆盖头和数据（含填充）。"""
    body = elf + bytes(-len(elf) % 4)
    total = 24 + len(body) + 4
    head = struct.pack("<6I", total, (chip << 16) | 0x0102, 0, 0, 0, chip_rev)
    return head + body + struct.pack("<I", zlib.crc32(head + body) & 0xFFFFFFFF)


def ota_sig(key: bytes, sid: int, size: int, sha256: str, url: str) -> str:
    """ota 命令的 sig：HMAC-SHA256(key, "<sid>|<size>|<sha256>|<url>") 的小写十六进制（docs/devlink.md 第 2 节）。"""
    return hmac.new(key, f"{sid}|{size}|{sha256}|{url}".encode(), hashlib.sha256).hexdigest()


class Sim:
    def __init__(self, host: str, port: int, dev: str = "SIM1", username=None, password=None, ca=None,
                 chunk: int = 180, fw: str = "0000000000000000"):
        self.dev, self.chunk, self.fw = dev, chunk, fw
        self.seq = {t: 0 for t in proto.TYPE_NAMES}
        self.ms0 = time.time()
        self.mark_id = 0
        self.received: list[dict] = []
        self.ota_outcome = "valid"  # valid / rollback / none
        self.e2e_wait = 10.0  # 新固件自检等 bridge 回 e2e_ack 的秒数（真固件是开机 120 秒内，docs/devlink.md 第 4 节）
        self._e2e_sid: int | None = None  # 正在等的 e2e_ack 的 sid
        self._e2e_got = threading.Event()
        self.ota_result: str | None = None  # 最近一次 OTA 的结局：valid / no_e2e_ack / rollback / no_mac（测试等它）
        self.pre_wait = 30.0  # 切换前等 Mac 回 e2e_ack 的秒数，等不到停在待切换（真固件一直等，dl_ota_sm.h）
        self.on_applied = None  # 可选：切换后、新固件开机前调用（测试用它模拟 Mac 在切换后睡着）
        self.new_fw: str | None = None
        self.fw_of = None  # 可选：bin 字节 -> 新固件 fw（测试里按假构建的规则算）
        self.ota_key: bytes | None = None  # 设了就像固件一样核对 ota 命令的 sig，不对回 reject
        self.lock = threading.Lock()
        c = mqtt.Client(callback_api_version=CallbackAPIVersion.VERSION2, client_id=f"s3g-sim-{dev}",
                        clean_session=True, protocol=mqtt.MQTTv311)
        if username:
            c.username_pw_set(username, password)
        if ca:
            c.tls_set(ca_certs=str(ca))
        c.will_set(proto.topic_app(dev), json.dumps({"online": 0}), qos=1, retain=True)
        # 回调在 paho 的网络线程里，里面不能等 PUBACK，所以转到别的线程处理
        c.on_message = lambda cl, ud, msg: threading.Thread(target=self._on_down, args=(msg.payload,), daemon=True).start()
        self.c = c
        self.connected = threading.Event()
        c.on_connect = self._on_connect
        c.connect(host, port, keepalive=30)
        c.loop_start()
        if not self.connected.wait(10):
            raise RuntimeError("sim 连不上 broker")

    def _on_connect(self, cl, ud, flags, rc, props):
        cl.subscribe(proto.topic_down(self.dev), qos=1)
        cl.publish(proto.topic_app(self.dev), json.dumps({"online": 1, "ble": 1, "t": int(time.time())}), qos=1, retain=True)
        self.connected.set()

    def close(self, graceful: bool = True):
        if graceful:
            self.c.publish(proto.topic_app(self.dev), json.dumps({"online": 0}), qos=1, retain=True).wait_for_publish(5)
        self.c.disconnect()
        self.c.loop_stop()

    def now_ms(self) -> int:
        return int((time.time() - self.ms0) * 1000)

    # ---------- 上行 ----------
    def send(self, t: int, payload: bytes) -> None:
        with self.lock:
            s = self.seq[t]
            self.seq[t] = (s + 1) & 0xFFFF
        info = self.c.publish(proto.topic_up(self.dev), proto.build(t, s, payload), qos=1)
        if self.c.is_connected():
            info.wait_for_publish(5)

    def skip(self, t: int, n: int = 1) -> None:
        """故意跳过 n 个 seq，模拟丢帧。"""
        with self.lock:
            self.seq[t] = (self.seq[t] + n) & 0xFFFF

    def reboot_seq(self) -> None:
        with self.lock:
            self.seq = {t: 0 for t in proto.TYPE_NAMES}
        self.ms0 = time.time()

    def event(self, j: dict) -> None:
        self.send(proto.EVENT, json.dumps(j, ensure_ascii=False).encode())

    _log_no = 0

    def log(self, lines: list[str]) -> None:
        ms = self.now_ms()
        first = self._log_no
        self._log_no += len(lines)
        self.send(proto.LOG, proto.build_log(first, 0, [(ms + i, s) for i, s in enumerate(lines)]))

    def log_at(self, first: int, lost: int, lines: list[tuple[int, str]]) -> None:
        self.send(proto.LOG, proto.build_log(first, lost, lines))

    def metric(self, **kv) -> None:
        j = {"t": self.now_ms(), "up": int(time.time() - self.ms0), "heap": 180000, "heap_min": 150000,
             "psram": 7_000_000, "cpu": 37, "spd": 0, "mode": "moto", "phone": 1, "rssi": -60, "fw": self.fw}
        j.update(kv)
        self.send(proto.METRIC, json.dumps(j).encode())

    def boot(self, reset: str = "poweron", ota_state: str = "valid", **kv) -> None:
        self.event({"ev": "boot", "reset": reset, "fw": self.fw, "ota_state": ota_state, **kv})

    def mark(self) -> int:
        self.mark_id += 1
        self.event({"ev": "mark", "id": self.mark_id, "t": self.now_ms()})
        return self.mark_id

    def voice(self, ulaw: bytes) -> int:
        self.mark_id += 1
        mid = self.mark_id
        self.event({"ev": "voice", "id": mid, "bytes": len(ulaw), "ms": len(ulaw) // 8})
        step = self.chunk - 8
        for off in range(0, len(ulaw), step):
            self.send(proto.AUDIO, proto.build_audio(mid, off, ulaw[off:off + step]))
        self.send(proto.AUDIO_END, json.dumps({"id": mid, "bytes": len(ulaw), "rate": 8000, "fmt": "ulaw"}).encode())
        return mid

    def coredump(self, core: bytes, fw: str | None = None, drop_chunk: int | None = None) -> None:
        self.event({"ev": "coredump", "bytes": len(core)})
        step = self.chunk - 4
        for i, off in enumerate(range(0, len(core), step)):
            if i == drop_chunk:
                self.skip(proto.CORE)
                continue
            self.send(proto.CORE, proto.build_core(off, core[off:off + step]))
        self.send(proto.CORE_END, json.dumps({"bytes": len(core), "fw": fw or self.fw}).encode())

    # ---------- 下行 ----------
    def _on_down(self, payload: bytes):
        try:
            j = json.loads(payload)
        except json.JSONDecodeError:
            return
        self.received.append(j)
        op = j.get("op")
        if op == "ota":
            self._do_ota(j)
            return
        if op == "reboot":
            self.event({"ev": "reject", "op": "reboot", "reason": "moving"})
            return
        if op == "e2e_ack":  # 同固件 dl_valid_e2e_ack：不在等回 idle，sid 不对回 sid
            if self._e2e_sid is None:
                self.event({"ev": "reject", "op": op, "reason": "idle"})
            elif j.get("sid") != self._e2e_sid:
                self.event({"ev": "reject", "op": op, "reason": "sid"})
            else:
                self.event({"ev": "ack", "op": op})
                self._e2e_got.set()
            return
        self.event({"ev": "ack", "op": op})

    def _wait_e2e(self, sid, wait: float, pre: bool = False) -> bool:
        """发 e2e 请求（pre 时每秒再发一次，像固件待切换时一直问），等 sid 对得上的 e2e_ack，最多 wait 秒。"""
        self._e2e_got.clear()
        self._e2e_sid = sid
        end = time.time() + wait
        got = False
        while not got and time.time() < end:
            self.event({"ev": "e2e", "sid": sid, "pre": 1} if pre else {"ev": "e2e", "sid": sid})
            got = self._e2e_got.wait(min(1.0, end - time.time()) if pre else wait)
        self._e2e_sid = None
        return got

    def _do_ota(self, j: dict) -> None:
        sid = j.get("sid")
        if self.ota_key is not None:
            want = ota_sig(self.ota_key, sid, j.get("size"), j.get("sha256"), j.get("url"))
            if not hmac.compare_digest(str(j.get("sig", "")), want):
                self.event({"ev": "reject", "op": "ota", "reason": "sig", "sid": sid})
                return
        self.event({"ev": "ack", "op": "ota"})
        try:
            with urllib.request.urlopen(j["url"], timeout=20) as r:
                data = r.read()
        except Exception as e:
            self.event({"ev": "ota", "st": "abort", "pct": 0, "reason": f"download: {e}"[:60], "sid": sid})
            return
        self.event({"ev": "ota", "st": "recv", "pct": 100, "sid": sid})
        if len(data) != j.get("size") or hashlib.sha256(data).hexdigest() != j.get("sha256"):
            self.event({"ev": "ota", "st": "abort", "pct": 100, "reason": "sha256", "sid": sid})
            return
        self.event({"ev": "ota", "st": "ready", "pct": 100, "sid": sid})
        if self.ota_outcome == "none":
            return
        # 同固件 dl_ota_sm：切换前先问 Mac 在不在（e2e 带 pre），收到 sid 对得上的 e2e_ack 才切
        if not self._wait_e2e(sid, self.pre_wait, pre=True):
            self.ota_result = "no_mac"
            return
        self.event({"ev": "ota", "st": "applied", "pct": 100, "sid": sid})
        if self.on_applied:
            self.on_applied()
        old = self.fw
        self.fw = self.new_fw or (self.fw_of(data) if self.fw_of else "sim" + j["sha256"][:13])
        time.sleep(0.2)
        self.reboot_seq()
        self.boot(reset="sw", ota_state="pending_verify", sid=sid)
        if self.ota_outcome == "valid":
            # 同固件自检：发 e2e 请求，等 Mac 回 sid 对得上的 e2e_ack 才转正，等不到就回滚
            got = self._wait_e2e(sid, self.e2e_wait)
            self.metric()
            if got:
                self.event({"ev": "valid", "sid": sid})
                self.ota_result = "valid"
                return
            self.fw = old
            self.reboot_seq()
            self.boot(reset="sw", ota_state="valid", rollback="no_e2e_ack", sid=sid)
            self.ota_result = "no_e2e_ack"
        else:  # rollback：新固件 30 秒内崩了，bootloader 回到旧固件
            time.sleep(0.2)
            self.fw = old
            self.reboot_seq()
            self.boot(reset="panic", ota_state="valid", rollback="panic", sid=sid)
            self.ota_result = "rollback"


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="圆屏 + App 模拟器")
    ap.add_argument("--config")
    ap.add_argument("--id", default="SIM1")
    ap.add_argument("--fw", default="0000000000000000", help="当前固件 fw（ELF sha 前 16 位）")
    ap.add_argument("--new-fw", help="收到 ota 后新固件的 fw；不给就用 bin sha 拼一个假的")
    ap.add_argument("--ota-outcome", choices=["valid", "rollback", "none"], default="valid")
    sub = ap.add_subparsers(dest="cmd", required=True)
    d = sub.add_parser("demo")
    d.add_argument("--for", dest="dur", type=float, default=30)
    d.add_argument("--say", default="限速牌显示不对，前面是六十，屏上还是八十")
    s = sub.add_parser("serve")
    s.add_argument("--for", dest="dur", type=float, default=600)
    a = ap.parse_args(argv)
    try:
        cfg = cfgmod.load(a.config)
    except cfgmod.ConfigError as e:
        print(f"配置错误：{e}", file=sys.stderr)
        return 2
    b = cfg.broker
    sim = Sim(b.host, b.port, a.id, b.username, b.password, b.ca, fw=a.fw)
    sim.new_fw, sim.ota_outcome = a.new_fw, a.ota_outcome
    if a.cmd == "demo":
        sim.boot()
        sim.log(["I (100) app: 启动", "I (120) ble: 等手机", "W (900) uk: 限速牌数据过期"])
        sim.metric()
        sim.mark()
        sim.voice(make_voice(a.say))
        sim.coredump(flash_core(b"\x7fELF" + bytes(2000)), fw="ffffffffffffffff")
        print("demo 帧已发完", file=sys.stderr)
    t_end = time.time() + a.dur
    while time.time() < t_end:
        sim.metric()
        time.sleep(5)
    sim.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
