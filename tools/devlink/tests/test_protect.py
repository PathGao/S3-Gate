"""push_ota 的受保护路径（devlink/ota.py）：按实际的匹配方式（前缀、fnmatch、完整路径）逐个核对，
main/ble.c 只保护 devlink 那几行。autopilot 整圈的拒绝见 test_autopilot.py。"""

from __future__ import annotations

import subprocess
from pathlib import Path

import pytest

from conftest import git
from devlink.ota import PROTECTED, PROTECTED_LINES, is_protected, protected_lines_touched

HERE = Path(__file__).resolve().parent

RESCUE = [
    "components/devlink/devlink.c", "components/devlink/Kconfig",
    "components/devlink/dl_ota.c", "components/devlink/dl_ota_sm.c", "components/devlink/dl_ota_sm.h",
    "components/devlink/dl_valid.c", "components/devlink/dl_valid.h",
    "components/devlink/dl_sig.c", "components/devlink/dl_sig.h",
    "components/devlink/dl_frame.c", "components/devlink/dl_frame.h",
    "components/devlink/dl_cmd.c", "components/devlink/dl_cmd.h",
    "components/devlink/dl_evfmt.c", "components/devlink/dl_evfmt.h",
]


@pytest.mark.parametrize("path", RESCUE)
def test_rescue_paths_protected(path):
    assert is_protected(path, PROTECTED)
    # 列表里的文件都真的存在：模式写错（拼错名字、写成不起作用的模式）会在这里露出来
    assert (HERE.parents[2] / path).exists()


@pytest.mark.parametrize("path", ["components/devlink/dl_ui.c", "components/devlink/dl_auto.c", "components/devlink/dl_ring.c",
                                  "components/devlink/dl_logq.c", "components/devlink/dl_ulaw.c", "main/ble.c", "main/app.c"])
def test_other_paths_not_protected(path):
    assert not is_protected(path, PROTECTED)


BLE = """\
#include "ble.h"
#include "devlink.h"

static void on_csc(int v)
{
    s_speed = v;
}

static void on_phone_data(const uint8_t *p, size_t n)
{
    if (n > 4 && memcmp(p, "#DL,", 4) == 0) {
        devlink_on_cmd((const char *)p + 4, n - 4);
        return;
    }
    if (p[0] == 'M') {
        handle_bulk(p, n);
    }
}

bool ble_phone_bin(const uint8_t *p, size_t n)
{
    if (s_phone == NONE || !s_tx_sub) return false;
    return notify(p, n);
}
"""


@pytest.fixture
def ble_repo(tmp_path):
    repo = tmp_path / "r"
    (repo / "main").mkdir(parents=True)
    subprocess.run(["git", "init", "-q", "-b", "main", str(repo)], check=True)
    git(repo, "config", "user.email", "t@t")
    git(repo, "config", "user.name", "t")
    (repo / "main" / "ble.c").write_text(BLE)
    git(repo, "add", "-A")
    git(repo, "commit", "-qm", "init")
    return repo


def change(repo: Path, old: str, new: str) -> tuple[str, str]:
    base = git(repo, "rev-parse", "HEAD")
    p = repo / "main" / "ble.c"
    s = p.read_text()
    assert old in s
    p.write_text(s.replace(old, new))
    git(repo, "commit", "-qam", "改")
    return base, git(repo, "rev-parse", "HEAD")


@pytest.mark.parametrize("old,new", [
    ('memcmp(p, "#DL,", 4) == 0', 'memcmp(p, "#DX,", 4) == 0'),                # 改分流前缀
    ("        devlink_on_cmd((const char *)p + 4, n - 4);\n", ""),              # 删掉交给 devlink
    ("    if (s_phone == NONE || !s_tx_sub) return false;", "    return false;"),  # 改 devlink 发送接口的函数体
])
def test_ble_devlink_lines_touched(ble_repo, old, new):
    since, head = change(ble_repo, old, new)
    assert protected_lines_touched(ble_repo, since, head)


@pytest.mark.parametrize("old,new", [
    ("    s_speed = v;", "    s_speed = v * 2;"),                 # 别的蓝牙功能
    ("        handle_bulk(p, n);", "        handle_bulk2(p, n);"),  # 同一个函数里 MotoNav 的分支
])
def test_ble_other_lines_allowed(ble_repo, old, new):
    since, head = change(ble_repo, old, new)
    assert protected_lines_touched(ble_repo, since, head) == []


@pytest.mark.parametrize("doc", ["README.md", "autopilot/prompt.md", "config.example.toml"])
def test_lists_agree(doc):
    """同一份清单写在 ota.py、README、autopilot 的 prompt、配置示例四处：每个模式（按文件名部分）和每个关键字都要写到。"""
    text = (HERE.parent / doc).read_text()
    for p in PROTECTED:
        name = p if p.endswith("/") or "/" not in p else p.rsplit("/", 1)[1]
        assert name in text, f"{doc} 里没写 {p}"
    for path, marks in PROTECTED_LINES.items():
        assert path in text, f"{doc} 里没写 {path}"
        for m in marks:
            assert m in text, f"{doc} 里没写 {path} 的关键字 {m}"
