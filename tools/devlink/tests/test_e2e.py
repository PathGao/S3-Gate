"""sim → mosquitto → bridge → SQLite → MCP（Python 客户端经 stdio 调工具）。"""

from __future__ import annotations

import asyncio
import hashlib
import json
import sqlite3
import subprocess
import sys
import time

import pytest

from conftest import GATE_TOML, BridgeProc, git, make_repo
from devlink import proto
from devlink.call import call_tools, list_tools
from devlink.sim import Sim, flash_core, make_voice, ota_sig


def call(e, *calls):
    """经 MCP 调工具，返回文本列表；任何一个工具报错就失败。"""
    res = asyncio.run(call_tools(list(calls), str(e["cfg"])))
    for (err, text), (name, _) in zip(res, calls):
        assert not err, f"{name} 报错：{text}"
    return [t for _, t in res]


def db(e):
    c = sqlite3.connect(e["home"] / "devlink.sqlite")
    c.row_factory = sqlite3.Row
    return c


def wait_until(fn, timeout=15, what=""):
    end = time.time() + timeout
    while time.time() < end:
        v = fn()
        if v:
            return v
        time.sleep(0.2)
    raise AssertionError(f"超时：{what}")


def test_mcp_lists_all_tools(mkenv):
    e = mkenv(start_bridge=False)
    names = asyncio.run(list_tools(str(e["cfg"])))
    assert set(names) == {"status", "logs", "metrics", "events", "marks", "snaps", "coredumps", "send", "push_ota"}


def test_missing_config_is_clear(tmp_path):
    r = subprocess.run([sys.executable, "-m", "devlink.bridge", "--config", str(tmp_path / "nope.toml")],
                       capture_output=True, text=True)
    assert r.returncode == 2
    assert "找不到配置文件" in r.stderr and "config.example.toml" in r.stderr


def test_frames_logs_metrics_events(mkenv):
    e = mkenv()
    b = e["bridge"]
    sim = Sim("127.0.0.1", e["port"], "E1", fw="aaaaaaaaaaaaaaaa")
    try:
        sim.boot()
        sim.log(["I (10) app: 启动", "W (20) uk: 限速牌数据过期", "I (30) ble: 已连接"])
        sim.metric(heap=111111, cpu=42)
        sim.skip(proto.LOG, 2)  # 丢两帧
        sim.log_at(100, 5, [(5000, "E (5000) map: 地图块超时")])  # 圆屏缓冲覆盖了 5 行
        mid = sim.mark()
        sim.log_at(100, 0, [(5000, "E (5000) map: 地图块超时")])  # 标记时补发同一行，不该重复入库
        b.wait(rf"DEVLINK MARK dev=E1 id={mid} ")
        b.wait("DEVLINK BOOT dev=E1 reset=poweron fw=aaaaaaaaaaaaaaaa")
        wait_until(lambda: db(e).execute("SELECT COUNT(*) FROM logs WHERE dev='E1'").fetchone()[0] == 4, what="4 行日志")
        # 重复帧：同一 seq 再发一次，应被丢弃
        raw = proto.build(proto.LOG, 3, proto.build_log(0, 0, [(1, "dup")]))  # LOG 已发过 seq 3
        sim.c.publish(proto.topic_up("E1"), raw, qos=1).wait_for_publish(5)
        sim.metric()
        wait_until(lambda: db(e).execute("SELECT COUNT(*) FROM metrics WHERE dev='E1'").fetchone()[0] == 2, what="2 条指标")

        st, lg, lg_mark, lg_grep, mt, ev = call(
            e,
            ("status", {"device": "E1"}),
            ("logs", {"device": "E1", "since": "-5m"}),
            ("logs", {"device": "E1", "mark": mid, "around_s": 10}),
            ("logs", {"device": "E1", "grep": "限速"}),
            ("metrics", {"device": "E1", "keys": "heap,cpu"}),
            ("events", {"device": "E1", "ev": "boot"}),
        )
        assert "设备 E1：在线" in st and "App：在线" in st
        assert "fw=aaaaaaaaaaaaaaaa" in st and "ELF 未登记" in st
        assert "seq 1 次共 2" in st and "ring 1 次共 5" in st
        assert "共 4 行" in lg and "dup" not in lg
        assert "地图块超时" in lg_mark and "限速牌" in lg_mark  # 标记时刻附近的日志
        assert "共 1 行" in lg_grep and "限速牌数据过期" in lg_grep
        assert "heap: min 111111" in mt and "max 180000" in mt and "cpu: min 37" in mt
        assert '"reset": "poweron"' in ev
        assert len(lg.splitlines()) <= 81
    finally:
        sim.close()


def test_logs_limit(mkenv):
    e = mkenv()
    sim = Sim("127.0.0.1", e["port"], "E2")
    try:
        sim.log([f"I (1) x: line {i}" for i in range(300)])
        wait_until(lambda: db(e).execute("SELECT COUNT(*) FROM logs WHERE dev='E2'").fetchone()[0] == 300, what="300 行")
        [t] = call(e, ("logs", {"device": "E2", "limit": 20}))
        lines = t.splitlines()
        assert lines[0] == "共 300 行，只显示最后 20 行" and len(lines) == 21
        assert lines[-1].endswith("line 299")
    finally:
        sim.close()


def test_voice_mark_transcribed(mkenv):
    e = mkenv()
    b = e["bridge"]
    sim = Sim("127.0.0.1", e["port"], "E3")
    try:
        ulaw = make_voice("限速牌显示不对，前面是六十")
        mid = sim.voice(ulaw)
        line = b.wait(rf"DEVLINK VOICE dev=E3 id={mid} ", timeout=120)[0]
        assert "status=done" in line and "限速" in line
        [mk] = call(e, ("marks", {"device": "E3"}))
        assert f"标记 {mid}" in mk and "限速" in mk
        r = db(e).execute("SELECT wav_path, audio_missing, voice_ms FROM marks WHERE dev='E3'").fetchone()
        assert r["audio_missing"] == 0 and abs(r["voice_ms"] - len(ulaw) // 8) <= 1
        import wave

        with wave.open(r["wav_path"]) as w:
            assert w.getframerate() == 16000 and w.getnframes() == 2 * len(ulaw)
    finally:
        sim.close()


def test_crash_without_elf_and_incomplete(mkenv):
    e = mkenv()
    b = e["bridge"]
    sim = Sim("127.0.0.1", e["port"], "E4")
    try:
        sim.coredump(flash_core(b"\x7fELF" + bytes(1000)), fw="1234567890abcdef")
        line = b.wait("DEVLINK CRASH dev=E4 cd=1 ")[0]
        assert "status=no_elf" in line
        wait_until(lambda: any(j.get("op") == "cd_ack" for j in sim.received), what="cd_ack")
        sim.received.clear()
        sim.coredump(flash_core(b"\x7fELF" + bytes(1000)), fw="1234567890abcdef", drop_chunk=2)
        line = b.wait("DEVLINK CRASH dev=E4 cd=2 ")[0]
        assert "status=incomplete" in line
        time.sleep(1)
        assert not any(j.get("op") == "cd_ack" for j in sim.received), "缺字节的转储不该回 cd_ack"
        [cl, one] = call(e, ("coredumps", {"device": "E4"}), ("coredumps", {"id": 1}))
        assert "#1" in cl and "no_elf" in cl and "已确认" in cl and "#2" in cl and "未确认" in cl
        assert "找不到 fw=1234567890abcdef 的 ELF" in one
    finally:
        sim.close()


def test_send_waits_for_ack(mkenv):
    e = mkenv()
    sim = Sim("127.0.0.1", e["port"], "E5")
    try:
        sim.metric()
        wait_until(lambda: db(e).execute("SELECT COUNT(*) FROM metrics WHERE dev='E5'").fetchone()[0], what="指标")
        a, rj, bad = call(
            e,
            ("send", {"device": "E5", "op": "logs", "args": {"level": 4, "tag": "uk"}}),
            ("send", {"device": "E5", "op": "reboot"}),
            ("send", {"device": "E5", "op": "format_flash"}),
        )
        assert '圆屏回 ack' in a and '"op":"logs"' in a
        assert "圆屏回 reject" in rj and "moving" in rj
        assert "不认识的 op" in bad
        assert {"op": "logs", "level": 4, "tag": "uk"} in sim.received
    finally:
        sim.close()


def test_push_ota_end_to_end(mkenv, tmp_path):
    e = mkenv(GATE_TOML)
    b = e["bridge"]
    repo = make_repo(tmp_path)
    subprocess.run(["tools/fake_build.sh"], cwd=repo, check=True)
    sim = Sim("127.0.0.1", e["port"], "E6", fw="0000000000000000")
    sim.ota_key = (e["home"] / "ota.key").read_bytes()  # 像固件一样核对 sig
    try:
        sim.metric()
        wait_until(lambda: db(e).execute("SELECT COUNT(*) FROM metrics WHERE dev='E6'").fetchone()[0], what="指标")
        # 没跑 gate：拒绝
        [r0] = call(e, ("push_ota", {"device": "E6", "build_dir": str(repo / "build")}))
        assert r0.startswith("拒绝推送") and "没有 devlink-gate 记录" in r0
        g = subprocess.run([sys.executable, "-m", "devlink.gate", "--config", str(e["cfg"]), "--repo", str(repo)],
                           capture_output=True, text=True)
        assert g.returncode == 0, g.stdout + g.stderr
        # 重新构建过（bin 变新但内容一样）不影响；改源码不提交：拒绝
        elf = repo / "build" / "S3-Gate.elf"
        elf_sha = hashlib.sha256(elf.read_bytes()).hexdigest()
        sim.new_fw = elf_sha[:16]
        [dry, r1] = call(
            e,
            ("push_ota", {"device": "E6", "build_dir": str(repo / "build"), "dry_run": True}),
            ("push_ota", {"device": "E6", "build_dir": str(repo / "build")}),
        )
        assert dry.startswith("dry-run 通过护栏") and "cp " in dry
        assert r1.startswith("已推送 sid=1"), r1
        bin_sha = hashlib.sha256((repo / "build" / "S3-Gate.bin").read_bytes()).hexdigest()
        assert (e["home"] / "vps-fw" / bin_sha).exists()
        b.wait("DEVLINK OTA dev=E6 st=ready")
        # 新固件要等 bridge 回 e2e_ack（同一个 sid）才转正
        b.wait("DEVLINK E2E dev=E6 sid=1")
        b.wait(f"DEVLINK VALID dev=E6 fw={elf_sha[:16]}")
        assert {"op": "e2e_ack", "sid": 1} in sim.received
        ota = [j for j in sim.received if j.get("op") == "ota"][0]
        assert ota["sha256"] == bin_sha and ota["sid"] == 1 and ota["url"].endswith("/" + bin_sha)
        assert ota["sig"] == ota_sig(sim.ota_key, 1, ota["size"], bin_sha, ota["url"])
        [st] = call(e, ("status", {"device": "E6"}))
        assert "最近 OTA sid=1：valid" in st and "ELF 已登记" in st
        # ELF 登记后，同 fw 的转储能找到 ELF，交给 esp_coredump（假转储解析失败，走 parse_error）
        sim.coredump(flash_core(b"\x7fELF" + bytes(500)), fw=elf_sha[:16])
        line = b.wait("DEVLINK CRASH dev=E6 ", timeout=120)[0]
        assert "status=parse_error" in line and "no_elf" not in line
        # 改了源码没提交：拒绝
        (repo / "main" / "app.c").write_text("int main(void) { return 1; }\n")
        [r2] = call(e, ("push_ota", {"device": "E6", "build_dir": str(repo / "build")}))
        assert "未提交的改动" in r2
    finally:
        sim.close()


def test_rollback_detected(mkenv, tmp_path):
    e = mkenv(GATE_TOML)
    b = e["bridge"]
    repo = make_repo(tmp_path)
    git(repo, "status")
    g = subprocess.run([sys.executable, "-m", "devlink.gate", "--config", str(e["cfg"]), "--repo", str(repo)],
                       capture_output=True, text=True)
    assert g.returncode == 0, g.stdout
    elf_sha = hashlib.sha256((repo / "build" / "S3-Gate.elf").read_bytes()).hexdigest()
    sim = Sim("127.0.0.1", e["port"], "E7", fw="0101010101010101")
    sim.new_fw, sim.ota_outcome = elf_sha[:16], "rollback"
    try:
        sim.metric()
        wait_until(lambda: db(e).execute("SELECT COUNT(*) FROM metrics WHERE dev='E7'").fetchone()[0], what="指标")
        [r] = call(e, ("push_ota", {"device": "E7", "build_dir": str(repo / "build")}))
        assert r.startswith("已推送"), r
        line = b.wait("DEVLINK ROLLBACK dev=E7 ")[0]
        assert "fw=0101010101010101" in line and f"pushed={elf_sha[:16]}" in line
        assert not [ln for ln in b.lines() if "VALID dev=E7" in ln]
    finally:
        sim.close()


def test_switch_waits_for_mac(mkenv, tmp_path):
    """Mac 不在（bridge 没跑）：新固件下好了也不切，一直问；bridge 起来回了 e2e_ack 才切，切完自检通过。"""
    e = mkenv(GATE_TOML)
    e["bridge"].close()
    repo = make_repo(tmp_path)
    g = subprocess.run([sys.executable, "-m", "devlink.gate", "--config", str(e["cfg"]), "--repo", str(repo)],
                       capture_output=True, text=True)
    assert g.returncode == 0, g.stdout
    elf_sha = hashlib.sha256((repo / "build" / "S3-Gate.elf").read_bytes()).hexdigest()
    sim = Sim("127.0.0.1", e["port"], "E14", fw="0303030303030303")
    sim.new_fw = elf_sha[:16]
    try:
        sim.metric()
        [r] = call(e, ("push_ota", {"device": "E14", "build_dir": str(repo / "build")}))
        assert r.startswith("已推送"), r
        wait_until(lambda: len([j for j in sim.received if j.get("op") == "ota"]), what="收到 ota")
        time.sleep(3)  # Mac 不在的这几秒：不切
        assert sim.fw == "0303030303030303" and sim.ota_result is None
        b = BridgeProc(e["cfg"], e["home"])
        e["bridge"] = b
        b.wait(f"DEVLINK VALID dev=E14 fw={elf_sha[:16]}")
        assert sim.ota_result == "valid"
        assert not [ln for ln in b.lines() if "ROLLBACK dev=E14" in ln]
    finally:
        sim.close()


def test_no_e2e_ack_rolls_back(mkenv, tmp_path):
    """切换时 Mac 在，切完 Mac 就睡了（bridge 停了）：新固件等不到端到端确认，回滚，原因 no_e2e_ack。
    bridge 之后起来，从 broker 补收：认出回滚；对过期的 e2e 请求补回的 e2e_ack 被圆屏拒掉（不在等了）。"""
    e = mkenv(GATE_TOML)
    repo = make_repo(tmp_path)
    g = subprocess.run([sys.executable, "-m", "devlink.gate", "--config", str(e["cfg"]), "--repo", str(repo)],
                       capture_output=True, text=True)
    assert g.returncode == 0, g.stdout
    elf_sha = hashlib.sha256((repo / "build" / "S3-Gate.elf").read_bytes()).hexdigest()
    sim = Sim("127.0.0.1", e["port"], "E12", fw="0202020202020202")
    sim.new_fw, sim.e2e_wait = elf_sha[:16], 1.5
    sim.on_applied = lambda: e["bridge"].close()
    try:
        sim.metric()
        [r] = call(e, ("push_ota", {"device": "E12", "build_dir": str(repo / "build")}))
        assert r.startswith("已推送"), r
        wait_until(lambda: sim.ota_result, timeout=20, what="OTA 结局")
        assert sim.ota_result == "no_e2e_ack" and sim.fw == "0202020202020202"
        time.sleep(0.5)
        b = BridgeProc(e["cfg"], e["home"])
        e["bridge"] = b
        line = b.wait("DEVLINK ROLLBACK dev=E12 ")[0]
        assert "fw=0202020202020202" in line and "sid=1" in line
        assert not [ln for ln in b.lines() if "VALID dev=E12" in ln]
        rb = db(e).execute("SELECT json FROM events WHERE dev='E12' AND ev='boot' ORDER BY id DESC LIMIT 1").fetchone()
        assert json.loads(rb[0])["rollback"] == "no_e2e_ack"
        wait_until(lambda: db(e).execute("SELECT 1 FROM events WHERE dev='E12' AND ev='reject' "
                                         "AND json LIKE '%e2e_ack%idle%'").fetchone(), what="过期 e2e_ack 被拒")
    finally:
        sim.close()


def test_send_cannot_forge_e2e_ack(mkenv):
    """e2e_ack 只由 bridge 自动回：send 不发，免得 agent 替坏固件转正。"""
    e = mkenv()
    sim = Sim("127.0.0.1", e["port"], "E13")
    try:
        sim.metric()
        wait_until(lambda: db(e).execute("SELECT COUNT(*) FROM metrics WHERE dev='E13'").fetchone()[0], what="指标")
        r1, r2 = call(e, ("send", {"device": "E13", "op": "e2e_ack", "args": {"sid": 1}, "wait_s": 1}),
                      ("send", {"device": "E13", "op": "mark", "args": {"op": "e2e_ack", "sid": 1}, "wait_s": 1}))
        assert not r1.startswith("已发") and "bridge" in r1
        assert not r2.startswith("已发")
        time.sleep(0.5)
        assert not [j for j in sim.received if j.get("op") == "e2e_ack"]
    finally:
        sim.close()


def test_rate_limit(mkenv, tmp_path):
    e = mkenv(GATE_TOML)
    repo = make_repo(tmp_path)
    subprocess.run([sys.executable, "-m", "devlink.gate", "--config", str(e["cfg"]), "--repo", str(repo)], check=True,
                   capture_output=True)
    c = db(e)
    now = time.time()
    c.executemany("INSERT INTO ota_sessions(sid, dev, ts, last_state) VALUES(?,?,?,?)",
                  [(i, "E8", now - 600, "valid") for i in range(1, 5)])
    c.commit()
    [r] = call(e, ("push_ota", {"device": "E8", "build_dir": str(repo / "build")}))
    assert "限速" in r and "4 次" in r
    c.execute("UPDATE ota_sessions SET ts=? WHERE sid=1", (now - 4000,))  # 一条滑出一小时窗口
    c.commit()
    [r] = call(e, ("push_ota", {"device": "E8", "build_dir": str(repo / "build"), "dry_run": True}))
    assert r.startswith("dry-run 通过护栏"), r


def test_gate_failure_blocks_push(mkenv, tmp_path):
    e = mkenv(GATE_TOML)
    repo = make_repo(tmp_path)
    (repo / "main" / "app.c").write_text("BREAK\n")
    git(repo, "commit", "-qam", "坏")
    subprocess.run(["tools/fake_build.sh"], cwd=repo, check=True)
    g = subprocess.run([sys.executable, "-m", "devlink.gate", "--config", str(e["cfg"]), "--repo", str(repo)],
                       capture_output=True, text=True)
    assert g.returncode == 1 and "测试=不过" in g.stdout
    [r] = call(e, ("push_ota", {"device": "E9", "build_dir": str(repo / "build")}))
    assert "gate 记录不通过" in r


def test_send_cannot_push_ota(mkenv):
    """ota 只能走 push_ota（gate、限速、签名）。send 不发 ota，args 里的 op 也盖不掉已校验的 op。"""
    e = mkenv()
    sim = Sim("127.0.0.1", e["port"], "E10")
    try:
        sim.metric()
        wait_until(lambda: db(e).execute("SELECT COUNT(*) FROM metrics WHERE dev='E10'").fetchone()[0], what="指标")
        ota = {"url": "http://x/y", "size": 1, "sha256": "0" * 64, "sid": 99}
        r1, r2, r3 = call(
            e,
            ("send", {"device": "E10", "op": "ota", "args": ota, "wait_s": 1}),
            ("send", {"device": "E10", "op": "logs", "args": {"op": "ota", **ota}, "wait_s": 1}),
            ("send", {"device": "E10", "op": "ota_cancel", "wait_s": 3}),
        )
        assert "push_ota" in r1 and not r1.startswith("已发")
        assert not r2.startswith("已发") and "op" in r2
        assert "圆屏回 ack" in r3
        time.sleep(0.5)
        assert [j["op"] for j in sim.received] == ["ota_cancel"]
        assert [r[0] for r in db(e).execute("SELECT op FROM sent WHERE dev='E10'")] == ["ota_cancel"]
    finally:
        sim.close()


def test_push_ota_requires_key(mkenv, tmp_path):
    e = mkenv(GATE_TOML, start_bridge=False)
    repo = make_repo(tmp_path)
    subprocess.run([sys.executable, "-m", "devlink.gate", "--config", str(e["cfg"]), "--repo", str(repo)], check=True,
                   capture_output=True)
    sqlite3.connect(e["home"] / "devlink.sqlite").execute("INSERT INTO devices(dev) VALUES('E11')").connection.commit()
    (e["home"] / "ota.key").write_bytes(b"short")
    [r] = call(e, ("push_ota", {"device": "E11", "build_dir": str(repo / "build"), "dry_run": True}))
    assert r.startswith("拒绝推送") and "32 字节" in r
    (e["home"] / "ota.key").unlink()
    [r] = call(e, ("push_ota", {"device": "E11", "build_dir": str(repo / "build"), "dry_run": True}))
    assert r.startswith("拒绝推送") and "ota.key" in r


@pytest.mark.parametrize("opt", ["CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE", "CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH"])
def test_gate_requires_rollback_and_coredump(mkenv, tmp_path, opt):
    """构建出来的配置里回滚或 flash 转储没开（例如沿用旧 sdkconfig）：gate 不过。"""
    e = mkenv(GATE_TOML, start_bridge=False)
    repo = make_repo(tmp_path)
    b = repo / "tools" / "fake_build.sh"
    b.write_text(b.read_text() + f"grep -v {opt} build/config/sdkconfig.h > build/t && mv build/t build/config/sdkconfig.h\n")
    git(repo, "commit", "-qam", "旧 sdkconfig")
    g = subprocess.run([sys.executable, "-m", "devlink.gate", "--config", str(e["cfg"]), "--repo", str(repo)],
                       capture_output=True, text=True)
    assert g.returncode == 1 and "构建=不过" in g.stdout and opt in g.stdout, g.stdout
    row = db(e).execute("SELECT build_ok FROM gate_runs ORDER BY id DESC LIMIT 1").fetchone()
    assert row["build_ok"] == 0
