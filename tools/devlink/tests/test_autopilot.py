"""autopilot 整圈：设备事件 → autopilot → 假 claude（改文件、commit、gate、经 MCP 调 push_ota）→ sim 下载、回 boot/valid。
护栏逐条测：构建失败不推、限速、每轮 1 个 commit、受保护路径、不碰 main、崩溃熔断、回滚熔断。"""

from __future__ import annotations

import hashlib
import json
import sqlite3
import sys
import time
from pathlib import Path

import pytest

from conftest import GATE_TOML, HERE, git, make_repo
from devlink import config as cfgmod
from devlink.autopilot import Autopilot
from devlink.sim import Sim, flash_core

FAKE_ESP = """#!/usr/bin/env bash
# 假 esp_coredump：不管参数，打一段固定调用栈
echo "Crashed task handle: 0x3fc9, name: 'main'"
echo "#0  0x42001234 in uk_draw (p=0x0) at main/uk.c:120"
echo "#1  0x42005678 in dial_refresh () at main/dial.c:88"
echo "#2  0x42009abc in lv_timer_handler () at lvgl/lv_timer.c:10"
"""


def fw_of(bin_bytes: bytes) -> str:
    """假构建：bin = 'BIN\\n'+源码，elf = 'ELF\\n'+源码。"""
    return hashlib.sha256(b"ELF\n" + bin_bytes[4:]).hexdigest()[:16]


@pytest.fixture
def ap(mkenv, tmp_path, monkeypatch):
    repo = make_repo(tmp_path)
    esp = tmp_path / "fake_esp.sh"
    esp.write_text(FAKE_ESP)
    esp.chmod(0o755)
    calls = tmp_path / "claude_calls.jsonl"
    monkeypatch.setenv("FAKE_CLAUDE_LOG", str(calls))

    def _make(dev: str, extra: str = "") -> dict:
        e = mkenv(GATE_TOML + f"""
[coredump]
python = "{esp}"
[autopilot]
repo = "{repo}"
worktree = "{tmp_path / 'wt'}"
claude_cmd = ["{sys.executable}", "{HERE / 'fake_claude.py'}"]
timeout_s = 300
""" + extra)
        e["repo"], e["wt"], e["calls"] = repo, tmp_path / "wt", calls
        e["ap"] = Autopilot(cfgmod.load(e["cfg"]))
        e["ap"].since()  # 记下起点
        sim = Sim("127.0.0.1", e["port"], dev, fw="0000000000000000")
        sim.fw_of = fw_of
        e["sim"] = sim
        sim.metric()
        _wait(lambda: q(e, "SELECT COUNT(*) FROM metrics WHERE dev=?", dev)[0][0], "指标")
        return e

    made = []

    def make(dev, extra=""):
        e = _make(dev, extra)
        made.append(e)
        return e

    yield make
    for e in made:
        e["sim"].close()


def q(e, sql, *a):
    c = sqlite3.connect(e["home"] / "devlink.sqlite")
    c.row_factory = sqlite3.Row
    return c.execute(sql, a).fetchall()


def _wait(fn, what, timeout=20):
    end = time.time() + timeout
    while time.time() < end:
        v = fn()
        if v:
            return v
        time.sleep(0.2)
    raise AssertionError(f"超时：{what}")


def cycle(e, cid):
    return q(e, "SELECT * FROM cycles WHERE id=?", cid)[0]


def journal(e) -> str:
    return (e["home"] / "journal.md").read_text()


def auto_mark(e, why="uk 数据过期"):
    e["sim"].event({"ev": "auto_mark", "why": why})
    _wait(lambda: q(e, "SELECT COUNT(*) FROM events WHERE ev='auto_mark' AND json LIKE ?", f"%{why}%")[0][0], "auto_mark 入库")


def test_full_loop(ap, monkeypatch):
    e = ap("A1")
    main0 = git(e["repo"], "rev-parse", "main")
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "fix")
    assert e["ap"].step() is None  # 没触发就不跑
    auto_mark(e)
    cid = e["ap"].step()
    assert cid == 1
    e["bridge"].wait("DEVLINK VALID dev=A1 ")
    e["ap"].step()  # 后续：记下 valid
    c = cycle(e, 1)
    assert c["status"] == "done" and c["ota_sid"] == 1 and c["commits"] == 1
    assert c["tests_ok"] == 1 and c["build_ok"] == 1 and c["valid"] == "valid"
    assert json.loads(c["files"]) == ["main/app.c"]
    assert git(e["repo"], "rev-parse", "main") == main0
    assert git(e["wt"], "rev-parse", "--abbrev-ref", "HEAD") == "devlink-auto"
    assert git(e["wt"], "rev-list", "--count", "main..HEAD") == "1"
    j = journal(e)
    assert "## 第 1 轮" in j and "auto_mark ×1" in j and "诊断：假诊断 fix" in j
    assert "测试过，构建过" in j and "OTA：sid=1 已推送" in j and "第 1 轮后续" in j and "设备发了 valid" in j
    # 无头 claude 的参数：精确授权，不跳过权限
    call0 = json.loads(e["calls"].read_text().splitlines()[0])
    argv = call0["argv"]
    assert "--dangerously-skip-permissions" not in argv and "bypassPermissions" not in argv
    assert argv[argv.index("--permission-mode") + 1] == "dontAsk"
    tools = argv[argv.index("--allowedTools") + 1:]
    assert "mcp__devlink__push_ota" in tools and "Bash(git commit*)" in tools
    assert not any("push" in t and t.startswith("Bash(git") for t in tools)
    assert "--strict-mcp-config" in argv and call0["cwd"] == str(e["wt"])
    assert "uk 数据过期" in call0["prompt"]
    # 同类合并：两条 auto_mark 一轮处理
    auto_mark(e, "第二条")
    auto_mark(e, "第三条")
    assert e["ap"].step() == 2
    assert len(json.loads(cycle(e, 2)["triggers"])) == 2
    assert "auto_mark ×2" in journal(e)
    assert e["ap"].step() is None


def test_build_failure_blocks_push(ap, monkeypatch):
    e = ap("A2")
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "break")
    auto_mark(e)
    e["ap"].step()
    c = cycle(e, 1)
    assert c["status"] == "blocked" and c["ota_sid"] is None and c["tests_ok"] == 0
    assert q(e, "SELECT COUNT(*) FROM ota_sessions")[0][0] == 0
    time.sleep(0.5)
    assert not [j for j in e["sim"].received if j.get("op") == "ota"]
    j = journal(e)
    assert "测试不过" in j and "拒绝推送" in j and "OTA：没推送" in j


def test_rate_limit_blocks_push(ap, monkeypatch):
    e = ap("A3")
    now = time.time()
    c = sqlite3.connect(e["home"] / "devlink.sqlite")
    c.executemany("INSERT INTO ota_sessions(sid, dev, ts, last_state) VALUES(?,?,?,?)",
                  [(i, "A3", now - 100, "valid") for i in range(1, 5)])
    c.commit()
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "fix")
    auto_mark(e)
    e["ap"].step()
    cy = cycle(e, 1)
    assert cy["status"] == "blocked" and cy["ota_sid"] is None
    assert "限速" in journal(e)


@pytest.mark.parametrize("mode,msg", [("two", "每轮只能有 1 个 commit"), ("protected", "受保护的路径")])
def test_commit_rules(ap, monkeypatch, mode, msg):
    e = ap("A4" + mode)
    monkeypatch.setenv("FAKE_CLAUDE_MODE", mode)
    auto_mark(e)
    e["ap"].step()
    assert cycle(e, 1)["status"] == "blocked"
    assert msg in journal(e)


# gate 会执行或读取的东西：测试、构建入口、构建配置、README 里的测试命令、devlink 自己
@pytest.mark.parametrize("path", ["test/test_level.c", "tools/idf.sh", "CMakeLists.txt", "components/devlink/CMakeLists.txt",
                                  "sdkconfig.defaults", "partitions.csv", "README.md", "tools/devlink/autopilot/host_tests.sh"])
def test_protected_paths_rejected_and_reverted(ap, monkeypatch, path):
    e = ap("A8")
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "protected")
    monkeypatch.setenv("FAKE_CLAUDE_FILE", path)
    auto_mark(e)
    e["ap"].step()
    c = cycle(e, 1)
    assert c["status"] == "blocked" and c["ota_sid"] is None
    assert "受保护的路径" in journal(e) and path in journal(e)
    # 被拒的 commit 不留给下一轮：分支退回本轮起点，补丁留档
    assert git(e["wt"], "rev-parse", "HEAD") == c["base_commit"]
    assert git(e["wt"], "status", "--porcelain") == ""
    patch = e["home"] / "cycles" / "1-rejected.patch"
    assert patch.exists() and path in patch.read_text()
    assert "已退回" in journal(e)


# 固件里的救命代码（OTA、签名、自检、帧、命令解析、Kconfig）：autopilot 改了推不出去，只能人审核后手动推
@pytest.mark.parametrize("path", ["components/devlink/dl_ota.c", "components/devlink/dl_valid.h",
                                  "components/devlink/devlink.c", "components/devlink/Kconfig"])
def test_rescue_code_rejected(ap, monkeypatch, path):
    e = ap("A10")
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "protected")
    monkeypatch.setenv("FAKE_CLAUDE_FILE", path)
    auto_mark(e)
    e["ap"].step()
    c = cycle(e, 1)
    assert c["status"] == "blocked" and c["ota_sid"] is None
    assert "受保护的路径" in journal(e) and path in journal(e)
    assert git(e["wt"], "rev-parse", "HEAD") == c["base_commit"]


def test_ble_devlink_dispatch_rejected(ap, monkeypatch):
    """main/ble.c 只保护 devlink 那几行：改分流的提交推不出去。"""
    e = ap("A11")
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "protected")
    monkeypatch.setenv("FAKE_CLAUDE_FILE", "main/ble.c")
    monkeypatch.setenv("FAKE_CLAUDE_TEXT", '    if (n > 4 && memcmp(p, "#DL,", 4) == 0) return;')
    auto_mark(e)
    e["ap"].step()
    c = cycle(e, 1)
    assert c["status"] == "blocked" and c["ota_sid"] is None
    assert "devlink 的分流" in journal(e) and "main/ble.c" in journal(e)
    assert git(e["wt"], "rev-parse", "HEAD") == c["base_commit"]


def test_ble_other_edit_allowed(ap, monkeypatch):
    """main/ble.c 里和 devlink 无关的改动（蓝牙其他功能的 bug）照常能推。"""
    e = ap("A12")
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "protected")
    monkeypatch.setenv("FAKE_CLAUDE_FILE", "main/ble.c")
    monkeypatch.setenv("FAKE_CLAUDE_TEXT", "static int s_csc_fix;")
    auto_mark(e)
    e["ap"].step()
    assert cycle(e, 1)["ota_sid"] == 1, journal(e)


def test_protected_checked_since_last_push(ap, monkeypatch):
    """受保护路径要比「上次成功推送（或启动基线）」到候选 HEAD 的完整差异，不只本轮。"""
    e = ap("A9")
    apl = e["ap"]
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "fix")
    auto_mark(e)
    assert apl.step() == 1 and cycle(e, 1)["ota_sid"] == 1
    pushed = git(e["wt"], "rev-parse", "HEAD")
    # 分支上混进一个没推过、改了测试的 commit（例如某轮推送前崩了、或有人手动提交）
    t = e["wt"] / "test" / "t.c"
    t.parent.mkdir(exist_ok=True)
    t.write_text("int main(void){return 0;}\n")
    git(e["wt"], "add", "-A")
    git(e["wt"], "commit", "-qm", "偷改测试")
    monkeypatch.setenv("FAKE_CLAUDE_N", "2")
    auto_mark(e, "第二条")
    assert apl.step() == 2
    c = cycle(e, 2)
    assert c["status"] == "blocked" and c["ota_sid"] is None
    assert "test/t.c" in journal(e)
    assert git(e["wt"], "rev-parse", "HEAD") == pushed


def test_crash_breaker(ap, monkeypatch):
    e = ap("A5")
    sim, apl = e["sim"], e["ap"]
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "fix")
    auto_mark(e)
    apl.step()  # 第 1 轮：推送，登记 ELF，设备换到新固件
    e["bridge"].wait("DEVLINK VALID dev=A5 ")
    sim.coredump(flash_core(b"\x7fELF" + bytes(300)))  # 用新固件的 fw，能找到 ELF，走（假的）esp_coredump
    line = e["bridge"].wait("DEVLINK CRASH dev=A5 ")[0]
    assert "status=parsed" in line and "uk_draw" in line
    sig = q(e, "SELECT sig FROM coredumps")[0][0]
    assert sig
    monkeypatch.setenv("FAKE_CLAUDE_N", "2")
    assert apl.step() == 2  # 第 2 轮：崩溃触发，修复并推送
    assert cycle(e, 2)["ota_sid"] == 2
    e["bridge"].wait("DEVLINK VALID dev=A5 ", count=2)
    sim.coredump(flash_core(b"\x7fELF" + bytes(300)))
    e["bridge"].wait("DEVLINK CRASH dev=A5 ", count=2)
    apl.check_breakers()
    assert not apl.state("halted"), "修复后只复发 1 次，不该熔断"
    sim.coredump(flash_core(b"\x7fELF" + bytes(300)))
    e["bridge"].wait("DEVLINK CRASH dev=A5 ", count=3)
    assert apl.step() is None
    h = apl.state("halted")
    assert h and sig in h and "又出现 2 次" in h
    assert "需要人处理" in journal(e)
    auto_mark(e, "熔断后")
    assert apl.step() is None, "熔断后不再开新一轮"
    assert len(q(e, "SELECT id FROM cycles")) == 2


def test_rollback_breaker(ap, monkeypatch):
    e = ap("A6")
    sim, apl = e["sim"], e["ap"]
    sim.ota_outcome = "rollback"
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "fix")
    auto_mark(e)
    assert apl.step() == 1
    e["bridge"].wait("DEVLINK ROLLBACK dev=A6 ")
    monkeypatch.setenv("FAKE_CLAUDE_N", "2")
    assert apl.step() == 2  # 回滚本身是触发
    assert "rollback" in cycle(e, 2)["triggers"]
    assert cycle(e, 1)["valid"] == "rolled_back"
    e["bridge"].wait("DEVLINK ROLLBACK dev=A6 ", count=2)
    assert apl.step() is None
    assert "回滚 2 次" in (apl.state("halted") or "")
    assert "新固件被回滚" in journal(e) and "需要人处理" in journal(e)


def test_main_touched_halts(ap, monkeypatch):
    e = ap("A7")
    git(e["repo"], "commit", "--allow-empty", "-qm", "用户自己的提交")  # 轮次之外 main 前进不算
    auto_mark(e)
    monkeypatch.setenv("FAKE_CLAUDE_MODE", "touch_main")  # 假 claude 把 main 挪到自己的 commit 上
    assert e["ap"].step() == 1
    assert "不许碰它" in (e["ap"].state("halted") or "")
    assert "需要人处理" in journal(e)
