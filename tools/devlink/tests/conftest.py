"""端到端测试的公共设施：本地 mosquitto（非默认端口）、临时 home 和配置、bridge 子进程、固件 HTTP 目录、假仓库。

起的进程都记 pid，测完按 pid 结束。不连任何外部服务器。
"""

from __future__ import annotations

import functools
import http.server
import os
import re
import shutil
import socket
import subprocess
import sys
import textwrap
import threading
import time
from pathlib import Path

import pytest

HERE = Path(__file__).resolve().parent
DEVLINK_DIR = HERE.parent
MOSQUITTO = shutil.which("mosquitto") or "/opt/homebrew/sbin/mosquitto"


def free_port() -> int:
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    p = s.getsockname()[1]
    s.close()
    return p


def wait_port(port: int, timeout: float = 10) -> None:
    end = time.time() + timeout
    while time.time() < end:
        try:
            socket.create_connection(("127.0.0.1", port), 0.3).close()
            return
        except OSError:
            time.sleep(0.1)
    raise TimeoutError(f"端口 {port} 没起来")


def kill(p: subprocess.Popen) -> None:
    if p.poll() is None:
        p.terminate()  # 按 pid
        try:
            p.wait(5)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait(5)


@pytest.fixture(scope="session")
def broker(tmp_path_factory):
    d = tmp_path_factory.mktemp("mosq")
    port = free_port()
    conf = d / "mosquitto.conf"
    conf.write_text(f"listener {port} 127.0.0.1\nallow_anonymous true\npersistence false\n")
    p = subprocess.Popen([MOSQUITTO, "-c", str(conf)], stdout=open(d / "log", "w"), stderr=subprocess.STDOUT)
    wait_port(port)
    yield {"port": port, "pid": p.pid}
    kill(p)


class FwServer:
    def __init__(self, root: Path):
        self.root = root
        root.mkdir(parents=True, exist_ok=True)
        h = functools.partial(http.server.SimpleHTTPRequestHandler, directory=str(root))
        h.log_message = lambda *a, **k: None
        self.httpd = http.server.ThreadingHTTPServer(("127.0.0.1", 0), h)
        self.port = self.httpd.server_address[1]
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()

    def close(self):
        self.httpd.shutdown()


def write_config(home: Path, port: int, http_port: int, extra: str = "") -> Path:
    home.mkdir(parents=True, exist_ok=True)
    key = home / "ota.key"  # 默认位置 <home>/ota.key：OTA 签名密钥，32 字节
    if not key.exists():
        key.write_bytes(os.urandom(32))
    cfg = home / "config.toml"
    cfg.write_text(textwrap.dedent(f"""
        [paths]
        home = "{home}"
        [broker]
        host = "127.0.0.1"
        port = {port}
        ca = ""
        client_id = "test-bridge-{home.parent.name}-{home.name}"
        [ota]
        upload_target = "{home / 'vps-fw'}"
        http_base = "http://127.0.0.1:{http_port}"
        verify_http = true
        [whisper]
        model = "{Path('~/.s3gate-devlink/models/ggml-small.bin').expanduser()}"
        [status]
        online_window_s = 60
    """) + extra)
    return cfg


class BridgeProc:
    def __init__(self, cfg: Path, home: Path):
        self.out = home / "bridge.out"
        self.err = home / "bridge.err"
        self.p = subprocess.Popen(
            [sys.executable, "-m", "devlink.bridge", "--config", str(cfg)],
            stdout=open(self.out, "w"), stderr=open(self.err, "w"), cwd=DEVLINK_DIR,
        )
        self.wait("DEVLINK CONNECTED", 15)

    def lines(self) -> list[str]:
        return self.out.read_text().splitlines() if self.out.exists() else []

    def wait(self, pattern: str, timeout: float = 20, count: int = 1) -> list[str]:
        rx = re.compile(pattern)
        end = time.time() + timeout
        while time.time() < end:
            hits = [ln for ln in self.lines() if rx.search(ln)]
            if len(hits) >= count:
                return hits
            if self.p.poll() is not None:
                break
            time.sleep(0.2)
        raise AssertionError(f"等不到 {pattern!r} ×{count}。stdout：\n" + "\n".join(self.lines()[-30:])
                             + "\nstderr：\n" + self.err.read_text()[-2000:])

    def close(self):
        kill(self.p)


@pytest.fixture
def mkenv(broker, tmp_path):
    """mkenv(extra_toml) -> 一套独立的 home + 配置 + bridge + 固件 HTTP 目录。测完按 pid 关 bridge。"""
    made = []

    def _make(extra: str = "", start_bridge: bool = True) -> dict:
        home = tmp_path / f"home{len(made)}"
        fw = FwServer(home / "vps-fw")
        cfg = write_config(home, broker["port"], fw.port, extra)
        e = {"home": home, "cfg": cfg, "fw": fw, "port": broker["port"], "tmp": tmp_path, "bridge": None}
        if start_bridge:
            e["bridge"] = BridgeProc(cfg, home)
        made.append(e)
        return e

    yield _make
    for e in made:
        if e["bridge"]:
            e["bridge"].close()
        e["fw"].close()


def git(repo, *a):
    return subprocess.run(["git", "-C", str(repo), *a], check=True, capture_output=True, text=True).stdout.strip()


FAKE_BUILD = """#!/usr/bin/env bash
# 假构建：从源码生成 build/S3-Gate.bin 和 .elf（内容随源码变，sha 也就跟着变）
set -e
mkdir -p build
{ echo BIN; cat main/app.c; } > build/S3-Gate.bin
{ echo ELF; cat main/app.c; } > build/S3-Gate.elf
echo '{"app_bin": "S3-Gate.bin", "app_elf": "S3-Gate.elf"}' > build/project_description.json
mkdir -p build/config
printf '#define CONFIG_DEVLINK 1\n#define CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE 1\n#define CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH 1\n' > build/config/sdkconfig.h
"""


def make_repo(root: Path) -> Path:
    """假的 S3-Gate 仓库：main/app.c、README、假构建脚本。"""
    repo = root / "repo"
    (repo / "main").mkdir(parents=True)
    (repo / "tools").mkdir()
    (repo / "main" / "app.c").write_text("int main(void) { return 0; }\n")
    (repo / "README.md").write_text("# fake\n")
    (repo / ".gitignore").write_text("build/\n")
    b = repo / "tools" / "fake_build.sh"
    b.write_text(FAKE_BUILD)
    b.chmod(0o755)
    subprocess.run(["git", "init", "-q", "-b", "main", str(repo)], check=True)
    git(repo, "config", "user.email", "t@t")
    git(repo, "config", "user.name", "t")
    git(repo, "add", "-A")
    git(repo, "commit", "-qm", "init")
    return repo


GATE_TOML = """
[gate]
test_cmd = "! grep -q BREAK main/app.c"
build_cmd = "tools/fake_build.sh"
build_dir = "build"
"""
