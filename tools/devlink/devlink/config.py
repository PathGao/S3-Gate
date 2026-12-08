"""读 ~/.s3gate-devlink/config.toml。

bridge、mcp、sim 共用。没有配置文件或缺必填项时抛 ConfigError，信息里写清楚该怎么办。
"""

from __future__ import annotations

import os
import tomllib
from dataclasses import dataclass, field
from pathlib import Path

DEFAULT_HOME = Path("~/.s3gate-devlink").expanduser()
DEFAULT_CONFIG = DEFAULT_HOME / "config.toml"
EXAMPLE_HINT = "示例在仓库 tools/devlink/config.example.toml，复制过去改：\n  mkdir -p ~/.s3gate-devlink && cp tools/devlink/config.example.toml ~/.s3gate-devlink/config.toml"


class ConfigError(Exception):
    pass


def _path(v: str | None, base: Path) -> Path | None:
    if not v:
        return None
    p = Path(os.path.expanduser(v))
    return p if p.is_absolute() else (base / p)


@dataclass
class Broker:
    host: str
    port: int
    username: str | None
    password: str | None
    ca: Path | None  # 为空表示不用 TLS（只在本地测试用）
    client_id: str  # bridge 的持久会话靠它认人，别和别的客户端重名


@dataclass
class Ota:
    upload_target: str  # "vps:/srv/s3g-fw" 走 scp；不带冒号的本地路径直接拷贝（测试用）
    http_base: str  # 圆屏下载用的 URL 前缀，最后拼上 sha256
    build_dir: Path | None
    verify_http: bool  # 上传后 HEAD 一下 URL，核对长度
    key: Path  # OTA 签名密钥（32 字节原始二进制），固件构建时读同一个文件


@dataclass
class Config:
    path: Path
    home: Path
    db: Path
    audio_dir: Path
    core_dir: Path
    elf_dir: Path
    broker: Broker
    ota: Ota
    whisper_cli: str
    whisper_model: Path | None
    whisper_lang: str
    coredump_python: Path | None
    coredump_gdb: Path | None
    coredump_chip: str
    online_window_s: int = 20
    extra: dict = field(default_factory=dict)

    def ensure_dirs(self) -> None:
        for d in (self.home, self.audio_dir, self.core_dir, self.elf_dir, self.db.parent):
            d.mkdir(parents=True, exist_ok=True)


def load(path: str | os.PathLike | None = None) -> Config:
    p = Path(path or os.environ.get("S3G_DEVLINK_CONFIG") or DEFAULT_CONFIG).expanduser()
    if not p.exists():
        raise ConfigError(f"找不到配置文件 {p}。\n{EXAMPLE_HINT}")
    try:
        raw = tomllib.loads(p.read_text("utf-8"))
    except tomllib.TOMLDecodeError as e:
        raise ConfigError(f"配置文件 {p} 不是合法 TOML：{e}") from e

    paths = raw.get("paths", {})
    home = _path(paths.get("home"), p.parent) or DEFAULT_HOME
    b = raw.get("broker")
    if not b or not b.get("host"):
        raise ConfigError(f"{p} 缺 [broker] host。{EXAMPLE_HINT}")
    ca = _path(b.get("ca"), home)
    if ca and not ca.exists():
        raise ConfigError(f"[broker] ca 指向的 CA 证书不存在：{ca}")
    broker = Broker(
        host=b["host"],
        port=int(b.get("port", 8883)),
        username=b.get("username") or None,
        password=b.get("password") or None,
        ca=ca,
        client_id=b.get("client_id", "s3g-mac-bridge"),
    )
    o = raw.get("ota", {})
    ota = Ota(
        upload_target=o.get("upload_target", ""),
        http_base=o.get("http_base", "").rstrip("/"),
        build_dir=_path(o.get("build_dir"), p.parent),
        verify_http=bool(o.get("verify_http", True)),
        key=_path(o.get("key"), home) or home / "ota.key",
    )
    w = raw.get("whisper", {})
    c = raw.get("coredump", {})
    return Config(
        path=p,
        home=home,
        db=_path(paths.get("db"), home) or home / "devlink.sqlite",
        audio_dir=_path(paths.get("audio"), home) or home / "audio",
        core_dir=_path(paths.get("cores"), home) or home / "cores",
        elf_dir=_path(paths.get("elf"), home) or home / "elf",
        broker=broker,
        ota=ota,
        whisper_cli=w.get("cli", "whisper-cli"),
        whisper_model=_path(w.get("model"), home) or home / "models" / "ggml-small.bin",
        whisper_lang=w.get("lang", "zh"),
        coredump_python=_path(c.get("python"), home),
        coredump_gdb=_path(c.get("gdb"), home),
        coredump_chip=c.get("chip", "esp32s3"),
        online_window_s=int(raw.get("status", {}).get("online_window_s", 20)),
        extra=raw,
    )
