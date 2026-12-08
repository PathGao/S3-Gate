"""bridge 的帧处理，直接调 Bridge.handle_up，不起 broker：OTA 会话归属、重投判重、超长声明。"""

from __future__ import annotations

import json

import pytest

from conftest import write_config
from devlink import config as cfgmod
from devlink import proto
from devlink.bridge import Bridge


@pytest.fixture
def br(tmp_path):
    cfg = cfgmod.load(write_config(tmp_path / "home", 1, 1))
    b = Bridge(cfg)
    b.seq = {}

    def up(dev, t, payload, seq=None):
        s = b.seq.get((dev, t), 0) if seq is None else seq
        b.seq[(dev, t)] = s + 1
        b.handle_up(dev, proto.build(t, s, payload), 1000.0 + len(b.seq))
        b.db.commit()

    def ev(dev, j, seq=None):
        up(dev, proto.EVENT, json.dumps(j).encode(), seq)

    b.up, b.ev = up, ev
    yield b
    b.db.close()


def sessions(b, dev="D1"):
    return {r[0]: r[1] for r in b.db.execute("SELECT sid, last_state FROM ota_sessions WHERE dev=?", (dev,))}


def add_session(b, sid, fw, state, dev="D1"):
    b.db.execute("INSERT INTO ota_sessions(sid, dev, ts, fw, last_state) VALUES(?,?,?,?,?)", (sid, dev, 900.0 + sid, fw, state))
    b.db.commit()


# ---------- F8：OTA 事件按 sid 找会话 ----------

def test_late_rollback_goes_to_its_own_session(br):
    """会话 1 已 applied、会话 2 已 sent，收到会话 1 的延迟回滚：必须标在会话 1。"""
    add_session(br, 1, "1111111111111111", "applied")
    add_session(br, 2, "2222222222222222", "sent")
    br.ev("D1", {"ev": "boot", "reset": "panic", "fw": "0000000000000000", "ota_state": "valid", "rollback": "panic", "sid": 1})
    assert sessions(br) == {1: "rolled_back", 2: "sent"}
    rb = br.db.execute("SELECT json FROM events WHERE ev='_rollback'").fetchone()
    assert json.loads(rb[0])["sid"] == 1 and json.loads(rb[0])["pushed"] == "1111111111111111"


def test_ota_event_with_sid_updates_that_session(br):
    add_session(br, 1, "1111111111111111", "ready")
    add_session(br, 2, "2222222222222222", "sent")
    br.ev("D1", {"ev": "ota", "st": "applied", "sid": 1})
    assert sessions(br) == {1: "applied", 2: "sent"}
    br.ev("D1", {"ev": "ota", "st": "recv", "pct": 40})  # 没 sid：退回按设备取最新
    assert sessions(br) == {1: "applied", 2: "recv"}


@pytest.mark.parametrize("boot_sid", [True, False])
def test_valid_after_lost_ready_applied(br, boot_sid):
    """ready、applied 都丢了，会话还停在 sent：新固件的 boot 和 valid 到了，仍要标 valid。"""
    add_session(br, 3, "3333333333333333", "sent")
    boot = {"ev": "boot", "reset": "sw", "fw": "3333333333333333", "ota_state": "pending_verify"}
    if boot_sid:
        boot["sid"] = 3
    br.ev("D1", boot)
    br.ev("D1", {"ev": "valid"})
    assert sessions(br) == {3: "valid"}


def test_valid_picks_session_of_running_fw(br):
    """会话 1 的新固件刚开机待验证，会话 2 已发出还在下载：valid 属于会话 1。"""
    add_session(br, 1, "1111111111111111", "applied")
    add_session(br, 2, "2222222222222222", "sent")
    br.ev("D1", {"ev": "boot", "reset": "sw", "fw": "1111111111111111", "ota_state": "pending_verify"})
    br.ev("D1", {"ev": "valid"})
    assert sessions(br) == {1: "valid", 2: "sent"}


def test_reject_and_selftest_err_with_sid(br):
    """固件按 sid 回 reject（例如签名不对）；selftest_err 之后的回滚仍算到那个会话上。sid 也可能是数字字符串。"""
    add_session(br, 1, "1111111111111111", "sent")
    add_session(br, 2, "2222222222222222", "sent")
    br.ev("D1", {"ev": "reject", "op": "ota", "reason": "sig", "sid": "2"})
    assert sessions(br) == {1: "sent", 2: "reject"}
    br.ev("D1", {"ev": "boot", "reset": "sw", "fw": "1111111111111111", "ota_state": "pending_verify", "sid": 1})
    assert sessions(br) == {1: "applied", 2: "reject"}
    br.ev("D1", {"ev": "ota", "st": "selftest_err", "step": "mark", "err": "ESP_FAIL", "sid": 1})
    br.ev("D1", {"ev": "boot", "reset": "sw", "fw": "0000000000000000", "ota_state": "valid", "rollback": "mark_failed", "sid": 1})
    assert sessions(br) == {1: "rolled_back", 2: "reject"}


# ---------- F9：重投的 seq=0 不算新开机 ----------

def test_redelivered_seq0_is_not_a_new_boot(br):
    boot = {"ev": "boot", "reset": "panic", "fw": "0000000000000000", "ota_state": "valid", "rollback": "panic"}
    br.ev("D1", boot, seq=0)
    br.ev("D1", boot, seq=0)  # QoS1 重投 / App 补发的同一帧
    assert br.db.execute("SELECT COUNT(*) FROM events WHERE ev='_rollback'").fetchone()[0] == 1
    assert br.db.execute("SELECT COUNT(*) FROM events WHERE ev='boot'").fetchone()[0] == 1
    assert br.db.execute("SELECT boot FROM devices WHERE dev='D1'").fetchone()[0] == 0


def test_seq0_with_new_content_is_a_new_boot(br):
    """崩溃循环：上一次开机只发出 EVENT seq=0 就崩了，这次开机的 seq=0 内容不同，算新开机。"""
    br.ev("D1", {"ev": "boot", "reset": "sw", "fw": "1111111111111111", "ota_state": "pending_verify"}, seq=0)
    br.ev("D1", {"ev": "boot", "reset": "panic", "fw": "0000000000000000", "ota_state": "valid", "rollback": "panic"}, seq=0)
    assert br.db.execute("SELECT COUNT(*) FROM events WHERE ev='boot'").fetchone()[0] == 2
    assert br.db.execute("SELECT COUNT(*) FROM events WHERE ev='_rollback'").fetchone()[0] == 1
    assert br.db.execute("SELECT boot FROM devices WHERE dev='D1'").fetchone()[0] == 1


# ---------- F12：语音、转储的 bytes 声明有上限 ----------

def test_voice_bytes_over_limit_dropped(br):
    br.up("D1", proto.AUDIO, proto.build_audio(1, 0, b"\xff" * 100))
    br.up("D1", proto.AUDIO_END, json.dumps({"id": 1, "bytes": 2_000_000, "rate": 8000, "fmt": "ulaw"}).encode())
    assert br.db.execute("SELECT COUNT(*) FROM marks WHERE wav_path IS NOT NULL").fetchone()[0] == 0
    assert br.db.execute("SELECT COUNT(*) FROM audio_chunks").fetchone()[0] == 0
    j = json.loads(br.db.execute("SELECT json FROM events WHERE ev='_oversize'").fetchone()[0])
    assert j["kind"] == "voice" and j["bytes"] == 2_000_000
    assert br.pending_jobs == []


def test_core_bytes_over_limit_dropped(br):
    br.up("D1", proto.CORE, proto.build_core(0, b"x" * 100))
    br.up("D1", proto.CORE_END, json.dumps({"bytes": 300_000, "fw": "1234567890abcdef"}).encode())
    assert br.db.execute("SELECT COUNT(*) FROM coredumps").fetchone()[0] == 0
    assert br.db.execute("SELECT COUNT(*) FROM core_chunks").fetchone()[0] == 0
    j = json.loads(br.db.execute("SELECT json FROM events WHERE ev='_oversize'").fetchone()[0])
    assert j["kind"] == "core" and j["bytes"] == 300_000
    assert br.pending_jobs == []  # 不回 cd_ack


def test_voice_and_core_within_limit_kept(br):
    br.up("D1", proto.AUDIO, proto.build_audio(1, 0, b"\xff" * 100))
    br.up("D1", proto.AUDIO_END, json.dumps({"id": 1, "bytes": 100}).encode())
    br.up("D1", proto.CORE, proto.build_core(0, b"x" * 100))
    br.up("D1", proto.CORE_END, json.dumps({"bytes": 100, "fw": "1234567890abcdef"}).encode())
    assert br.db.execute("SELECT COUNT(*) FROM marks WHERE wav_path IS NOT NULL").fetchone()[0] == 1
    assert br.db.execute("SELECT COUNT(*) FROM coredumps").fetchone()[0] == 1
    assert br.db.execute("SELECT COUNT(*) FROM events WHERE ev='_oversize'").fetchone()[0] == 0


# ---------- 新固件自检的端到端确认 ----------

def test_e2e_request_gets_ack_with_same_sid(br):
    """圆屏的 e2e 请求：bridge 提交后回 e2e_ack，带同一个 sid；不碰 OTA 会话状态。"""
    add_session(br, 7, "7777777777777777", "applied")
    br.ev("D1", {"ev": "e2e", "sid": 7})
    assert br.pending_jobs == [("e2e_ack", 7)]
    assert sessions(br) == {7: "applied"}


def test_pre_switch_ping_gets_ack(br):
    """待切换的固件问 Mac 在不在（e2e 带 pre）：一样回 e2e_ack、带同一个 sid。"""
    br.ev("D1", {"ev": "e2e", "sid": 9, "pre": 1})
    assert br.pending_jobs == [("e2e_ack", 9)]


def test_e2e_request_without_sid_acks_zero(br):
    """没有会话号的待验证开机（不是 WiFi OTA 来的）：按 sid 0 回。"""
    br.ev("D1", {"ev": "e2e"})
    assert br.pending_jobs == [("e2e_ack", 0)]


# ---------- fw 长短不一：固件报 9 位，push_ota 登记 16 位 ----------

def test_boot_with_9_char_fw_is_not_a_rollback(br):
    """OTA 后新固件开机，boot 里的 fw 是 9 位前缀：认作推送的那个（applied），不能当成回滚"""
    add_session(br, 3, "1a2b3c4d5e6f7a8b9c", "ready")
    br.ev("D1", {"ev": "boot", "reset": "sw", "fw": "1a2b3c4d5", "ota_state": "pending_verify", "sid": 3})
    assert sessions(br) == {3: "applied"}
    assert br.db.execute("SELECT COUNT(*) FROM events WHERE ev='_rollback'").fetchone()[0] == 0


def test_valid_finds_session_by_9_char_fw(br):
    add_session(br, 4, "1a2b3c4d5e6f7a8b9c", "applied")
    add_session(br, 5, "ffffffffffffffff", "ready")
    br.ev("D1", {"ev": "valid", "fw": "1a2b3c4d5"})
    assert sessions(br)[4] == "valid"


def test_core_end_uses_sha_inside_dump(br):
    """OTA 刚换过固件：CORE_END 的 fw 是现在跑的，转储里的是崩溃时的，存后者"""
    from devlink.sim import flash_core
    from test_coredump import core_elf_with_sha

    img = flash_core(core_elf_with_sha("1a2b3c4d5"))
    br.up("D1", proto.CORE, proto.build_core(0, img))
    br.up("D1", proto.CORE_END, json.dumps({"bytes": len(img), "fw": "999999999"}).encode())
    assert br.db.execute("SELECT fw FROM coredumps").fetchone()[0] == "1a2b3c4d5"
