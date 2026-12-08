"""autopilot/host_tests.sh：gate 的主机测试从 README「电脑上跑算法测试」那段选命令。devlink 的测试必须被选中。"""

from __future__ import annotations

import os
import subprocess
from pathlib import Path

from conftest import DEVLINK_DIR

SCRIPT = DEVLINK_DIR / "autopilot" / "host_tests.sh"
REPO = DEVLINK_DIR.parents[1]


def run(cwd: Path, **env) -> subprocess.CompletedProcess:
    return subprocess.run(["bash", str(SCRIPT)], cwd=cwd, capture_output=True, text=True, timeout=120,
                          env={**os.environ, **env})


def test_real_readme_selects_devlink_tests():
    r = run(REPO, HOST_TESTS_LIST="1")
    assert r.returncode == 0, r.stderr
    cmds = [ln for ln in r.stdout.splitlines() if ln.startswith("cc ")]
    readme = (REPO / "README.md").read_text()
    want = [ln for ln in readme.splitlines() if ln.startswith("cc -I ")]
    assert cmds == want and len(cmds) >= 21
    dl = [c for c in cmds if c.startswith("cc -I components/devlink ")]
    names = {"ring", "ota_sm", "frame", "ulaw", "auto", "cmd", "sig", "valid", "evfmt", "snap"}
    assert {n for n in names if any(f"test/test_dl_{n}.c" in c for c in dl)} == names
    # test_dl_cmd 那行用到 README 前一行定义的 $J，变量行要一起带上
    assert any(ln.startswith("J=") for ln in r.stdout.splitlines())


def _fake_repo(tmp_path: Path, dl_ok: bool) -> Path:
    (tmp_path / "test").mkdir()
    (tmp_path / "test" / "t_main.c").write_text("int main(void){return 0;}\n")
    (tmp_path / "test" / "t_dl.c").write_text(f"#include \"x.h\"\nint main(void){{return X{'' if dl_ok else '+1'};}}\n")
    (tmp_path / "inc").mkdir()
    (tmp_path / "inc" / "x.h").write_text("#define X 0\n")
    (tmp_path / "README.md").write_text(
        "# x\n\n别的段落：\n\n```bash\ncc -I main test/nope.c -o /tmp/nope && /tmp/nope\n```\n\n电脑上跑算法测试：\n\n```bash\n"
        "cc -I main test/t_main.c -o /tmp/t_main && /tmp/t_main\n"
        "J=inc   # 头文件目录\n"
        "cc -I components/devlink -I $J test/t_dl.c -o /tmp/t_dl && /tmp/t_dl\n"
        "```\n\n后面的段落：\n\n```bash\ncc -I main test/nope.c -o /tmp/nope && /tmp/nope\n```\n"
    )
    return tmp_path


def test_devlink_tests_actually_run(tmp_path):
    r = run(_fake_repo(tmp_path, dl_ok=True))
    assert r.returncode == 0, r.stdout + r.stderr
    assert "主机测试 2 组，失败 0 组" in r.stdout


def test_devlink_test_failure_fails_gate(tmp_path):
    r = run(_fake_repo(tmp_path, dl_ok=False))
    assert r.returncode != 0
    assert "失败：cc -I components/devlink" in r.stderr
