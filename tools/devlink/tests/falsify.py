"""证伪：对每条测试，把被测代码改坏一处，跑那条测试，必须变红；然后改回来。

  uv run python tests/falsify.py            # 全部
  uv run python tests/falsify.py rate       # 只跑名字含 rate 的
任何一条改坏后测试仍然通过，退出码非零。改动总会在 finally 里还原。
"""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
D = "devlink/"
T = "tests/test_e2e.py::"
A = "tests/test_autopilot.py::"
V = "tests/test_vps.py::"
B = "tests/test_bridge.py::"
H = "tests/test_host_tests.py::"
C = "tests/test_coredump.py::"
P = "tests/test_protect.py::"

# (测试, 文件, 原文, 改坏后)
CASES = [
    (T + "test_mcp_lists_all_tools", D + "mcp_server.py", "@mcp.tool()\ndef push_ota", "def push_ota"),
    (T + "test_missing_config_is_clear", D + "config.py", 'f"找不到配置文件 {p}。', 'f"no config {p}。'),
    (T + "test_frames_logs_metrics_events", D + "bridge.py", "elif d > 1:", "elif d > 100000:"),
    (T + "test_logs_limit", D + "mcp_server.py", "rows = rows[-limit:]", "rows = rows[:limit]"),
    (T + "test_voice_mark_transcribed", D + "media.py", "pcm8 = [ULAW[b] for b in ulaw]", "pcm8 = [0 for b in ulaw]"),
    (T + "test_crash_without_elf_and_incomplete", D + "bridge.py", "        if missing:\n            # 不回 cd_ack", "        if False:\n            # 不回 cd_ack"),
    (T + "test_send_waits_for_ack", D + "mcp_server.py", 'if json.loads(j).get("op") == op:', "if False:"),
    (T + "test_push_ota_end_to_end", D + "ota.py", 'url = f"{cfg.ota.http_base}/{bin_sha}"', 'url = f"{cfg.ota.http_base}/{bin_sha[:16]}"'),
    (T + "test_rollback_detected", D + "bridge.py", "if not (explicit or inferred):", "if True:"),
    (T + "test_rate_limit", D + "ota.py", "if n >= limit:", "if n > limit:"),
    (T + "test_gate_failure_blocks_push", D + "ota.py", 'if not (g["tests_ok"] and g["build_ok"]):', "if False:"),
    (A + "test_full_loop", D + "autopilot.py", "return self.run_cycle(dev, mine)", "return self.run_cycle(dev, mine[:1])"),
    (A + "test_build_failure_blocks_push", D + "gate.py", "res[key] = r.returncode == 0", "res[key] = True"),
    (A + "test_rate_limit_blocks_push", D + "ota.py", "if n >= limit:", "if n > limit:"),
    (A + "test_commit_rules[two-每轮只能有 1 个 commit]", D + "ota.py", "if n != 1:", "if n > 2:"),
    (A + "test_commit_rules[protected-受保护的路径]", D + "ota.py", 'bad = sorted({f for f in files if is_protected(f, a["protected"])})', "bad = []"),
    (A + "test_crash_breaker", D + "autopilot.py", 'if k >= self.a["crash_repeat_limit"]:', 'if k > self.a["crash_repeat_limit"]:'),
    (A + "test_rollback_breaker", D + "autopilot.py", 'if n >= self.a["rollback_limit"]:', 'if n > self.a["rollback_limit"]:'),
    (A + "test_main_touched_halts", D + "autopilot.py", "if main_before != main_after:", "if False:"),
    # F1：send 不发 ota，args 盖不掉 op；push_ota 带签名、要密钥
    (T + "test_send_cannot_push_ota", D + "mcp_server.py", 'if "op" in args and args["op"] != op:', "if False:"),
    (T + "test_push_ota_end_to_end", D + "ota.py", '"sig": ota_sig(key, sid, size, bin_sha, url)}', '"sig": ota_sig(key, sid, size, bin_sha, url + "x")}'),
    (T + "test_push_ota_requires_key", D + "ota.py", "if len(k) != 32:", "if False:"),
    # F2：受保护路径、从上次推送比、被拒的 commit 退回
    (A + "test_protected_paths_rejected_and_reverted[test/test_level.c]", D + "ota.py", '"README.md", "test/", ', '"README.md", '),
    (A + "test_protected_paths_rejected_and_reverted[components/devlink/CMakeLists.txt]", D + "ota.py", '"components/*/CMakeLists.txt",', ""),
    (A + "test_protected_paths_rejected_and_reverted[README.md]", D + "autopilot.py", 'git(wt, "reset", "-q", "--hard", target)', "None"),
    (A + "test_protected_checked_since_last_push", D + "ota.py", "since = pb[0] if pb and pb[0] else base", "since = base"),
    # F4：构建配置里回滚和 flash 转储要开
    (T + "test_gate_requires_rollback_and_coredump[CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE]", D + "gate.py",
     'bad = check_config(repo / g["build_dir"]) if res["build_ok"] else None', "bad = None"),
    # F6：devlink 测试被选中，变量行带上
    (H + "test_devlink_tests_actually_run", "autopilot/host_tests.sh", "cmds=\"$(grep -E '^cc -I ' ", "cmds=\"$(grep -E '^cc -I main ' "),
    (H + "test_devlink_tests_actually_run", "autopilot/host_tests.sh", 'bash -c "$vars"$\'\\n\'"$cmd"', 'bash -c "$cmd"'),
    # F7：转储按 flash 原始格式交给 esp_coredump
    (C + "test_parse_hands_flash_image_to_esp_coredump", D + "coredump.py", '"--core-format", "raw"]', '"--core-format", "elf"]'),
    # F8：按 sid 找会话
    (B + "test_late_rollback_goes_to_its_own_session", D + "bridge.py", "        sid = _sid(j)\n        sess = self._session(dev, sid)\n",
     "        sid = _sid(j)\n        sess = self._session(dev, None)\n"),
    (B + "test_valid_after_lost_ready_applied[False]", D + "bridge.py", "\"NOT IN ('valid', 'rolled_back', 'abort', 'reject') ORDER BY sid DESC LIMIT 1\"",
     "\"IN ('ready', 'applied') ORDER BY sid DESC LIMIT 1\""),
    (B + "test_reject_and_selftest_err_with_sid", D + "bridge.py", 'elif ev == "reject" and j.get("op") == "ota":', "elif False:"),
    # F9：先判重复再判归零
    (B + "test_redelivered_seq0_is_not_a_new_boot", D + "bridge.py", "if d == 0 and (f.seq != 0 or lh is None or lh == h):", "if d == 0 and f.seq != 0:"),
    (B + "test_seq0_with_new_content_is_a_new_boot", D + "bridge.py", "if d == 0 and (f.seq != 0 or lh is None or lh == h):", "if d == 0:"),
    # F12：bytes 声明上限
    (B + "test_voice_bytes_over_limit_dropped", D + "bridge.py", "if not 0 <= total <= VOICE_MAX_BYTES:", "if False:"),
    (B + "test_core_bytes_over_limit_dropped", D + "bridge.py", "if not 0 <= total <= CORE_MAX_BYTES:", "if False:"),
    # 新固件自检的端到端确认：bridge 原样带回 sid 回 e2e_ack；send 不许手发
    (B + "test_e2e_request_gets_ack_with_same_sid", D + "bridge.py", 'self.pending_jobs.append(("e2e_ack", sid))',
     'self.pending_jobs.append(("e2e_ack", 0))'),
    (T + "test_push_ota_end_to_end", D + "bridge.py", 'self.publish_down(dev, {"op": "e2e_ack", "sid": j[1]})', "pass"),
    (T + "test_send_cannot_forge_e2e_ack", D + "mcp_server.py", 'if op == "e2e_ack":', "if False:"),
    # 救命代码受保护；main/ble.c 只保护 devlink 那几行
    (A + "test_rescue_code_rejected[components/devlink/dl_ota.c]", D + "ota.py", '"components/devlink/dl_ota*", ', ""),
    (A + "test_ble_devlink_dispatch_rejected", D + "ota.py", "lines = protected_lines_touched(repo, since, head)", "lines = []"),
    (P + "test_ble_devlink_lines_touched", D + "ota.py", 'text = ln.split("@@", 2)[-1]', 'text = ""'),
    (P + "test_lists_agree", "README.md", "`dl_sig*`、", ""),
    (V + "test_setup_scripts_syntax", "vps/setup.sh", "set -euo pipefail\n", "set -euo pipefail\nif then\n"),
    (V + "test_auth_rejects", "vps/mosquitto-s3g.conf", "allow_anonymous false", "allow_anonymous true"),
    (V + "test_acl", "vps/acl", "user app\ntopic write s3g/+/up\ntopic write s3g/+/app\ntopic read s3g/+/down",
     "user app\ntopic readwrite s3g/#"),
]


def main() -> int:
    pick = sys.argv[1] if len(sys.argv) > 1 else ""
    bad = []
    for test, f, orig, broken in CASES:
        if pick not in test:
            continue
        p = ROOT / f
        src = p.read_text()
        assert src.count(orig) == 1, f"{f} 里找不到唯一的原文：{orig!r}"
        try:
            p.write_text(src.replace(orig, broken))
            r = subprocess.run([sys.executable, "-m", "pytest", "-q", "-x", "-p", "no:cacheprovider", test],
                               cwd=ROOT, capture_output=True, text=True, timeout=600)
        finally:
            p.write_text(src)
        red = r.returncode != 0
        print(f"{'变红，对' if red else '仍然绿，错'}  {test}  ←  {f}: {orig[:50]!r}", flush=True)
        if not red:
            bad.append(test)
    if bad:
        print(f"{len(bad)} 条测试抓不住改坏：{bad}")
        return 1
    print("全部证伪通过：每条测试在代码改坏后都变红")
    return 0


if __name__ == "__main__":
    sys.exit(main())
