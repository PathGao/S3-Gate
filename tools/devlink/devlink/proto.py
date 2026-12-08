"""docs/devlink.md 第 1、2、3 节的帧格式和主题名。只在这里定义，别处都 import。"""

from __future__ import annotations

import json
import struct
from dataclasses import dataclass

MAGIC = 0x01

LOG, METRIC, EVENT, AUDIO, AUDIO_END, CORE, CORE_END, SNAP, SNAP_END = 1, 2, 3, 4, 5, 6, 7, 8, 9
TYPE_NAMES = {
    LOG: "LOG",
    METRIC: "METRIC",
    EVENT: "EVENT",
    AUDIO: "AUDIO",
    AUDIO_END: "AUDIO_END",
    CORE: "CORE",
    CORE_END: "CORE_END",
    SNAP: "SNAP",
    SNAP_END: "SNAP_END",
}

# 第 2 节的下行命令
DOWN_OPS = {"mark", "logs", "reboot", "wifi", "ota", "ota_cancel", "cd_ack", "e2e_ack", "snap"}
# send 工具只放行这些：ota 只能走 push_ota（gate 记录、限速、autopilot 护栏、签名都在那里）；
# e2e_ack 只由 bridge 收到圆屏的 e2e 请求时自动回（它证明回路通了，让 agent 手发就能替坏固件转正）
SEND_OPS = DOWN_OPS - {"ota", "e2e_ack"}


def topic_up(dev: str) -> str:
    return f"s3g/{dev}/up"


def topic_down(dev: str) -> str:
    return f"s3g/{dev}/down"


def topic_app(dev: str) -> str:
    return f"s3g/{dev}/app"


SUB_UP = "s3g/+/up"
SUB_APP = "s3g/+/app"


def split_topic(topic: str) -> tuple[str, str] | None:
    """'s3g/AB12/up' -> ('AB12', 'up')。不是 s3g/<id>/<x> 形状的返回 None。"""
    parts = topic.split("/")
    if len(parts) != 3 or parts[0] != "s3g" or not parts[1]:
        return None
    return parts[1], parts[2]


class FrameError(ValueError):
    pass


@dataclass
class Frame:
    type: int
    seq: int
    payload: bytes

    @property
    def name(self) -> str:
        return TYPE_NAMES.get(self.type, f"T{self.type}")


def parse(data: bytes) -> Frame:
    """0x01 | type u8 | seq u16 LE | payload"""
    if len(data) < 4:
        raise FrameError(f"帧太短：{len(data)} 字节")
    if data[0] != MAGIC:
        raise FrameError(f"首字节不是 0x01：0x{data[0]:02x}")
    t = data[1]
    if t not in TYPE_NAMES:
        raise FrameError(f"未知 type {t}")
    (seq,) = struct.unpack_from("<H", data, 2)
    return Frame(t, seq, bytes(data[4:]))


def build(t: int, seq: int, payload: bytes) -> bytes:
    return bytes([MAGIC, t]) + struct.pack("<H", seq & 0xFFFF) + payload


def json_payload(f: Frame) -> dict:
    try:
        v = json.loads(f.payload.decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as e:
        raise FrameError(f"{f.name} 的 payload 不是 JSON：{e}") from e
    if not isinstance(v, dict):
        raise FrameError(f"{f.name} 的 payload 不是 JSON 对象")
    return v


def parse_log(payload: bytes) -> tuple[int, int, list[tuple[int | None, str]]]:
    """LOG：第一行 '#L <first_seq> <lost>'，之后每行 '<ms>\\t<日志行>'。

    返回 (first_seq, lost, [(ms, 行)])。没有制表符的行 ms 记 None，原样保留。
    """
    text = payload.decode("utf-8", errors="replace")
    lines = text.split("\n")
    head = lines[0].split()
    if len(head) != 3 or head[0] != "#L":
        raise FrameError(f"LOG 首行不是 '#L <first_seq> <lost>'：{lines[0][:40]!r}")
    try:
        first_seq, lost = int(head[1]), int(head[2])
    except ValueError as e:
        raise FrameError(f"LOG 首行数字不对：{lines[0][:40]!r}") from e
    out: list[tuple[int | None, str]] = []
    for ln in lines[1:]:
        if not ln:
            continue
        ms_s, sep, rest = ln.partition("\t")
        if sep and ms_s.isdigit():
            out.append((int(ms_s), rest.rstrip("\r")))
        else:
            out.append((None, ln.rstrip("\r")))
    return first_seq, lost, out


def build_log(first_seq: int, lost: int, lines: list[tuple[int, str]]) -> bytes:
    body = "".join(f"{ms}\t{s}\n" for ms, s in lines)
    return f"#L {first_seq} {lost}\n{body}".encode("utf-8")


def parse_audio(payload: bytes) -> tuple[int, int, bytes]:
    """AUDIO：mark_id u32 LE | off u32 LE | 数据"""
    if len(payload) < 8:
        raise FrameError("AUDIO payload 不足 8 字节")
    mark_id, off = struct.unpack_from("<II", payload, 0)
    return mark_id, off, payload[8:]


def build_audio(mark_id: int, off: int, data: bytes) -> bytes:
    return struct.pack("<II", mark_id, off) + data


def parse_snap(payload: bytes) -> tuple[int, int, bytes]:
    """SNAP：id u32 LE | off u32 LE | 数据（同 AUDIO）"""
    return parse_audio(payload)


def parse_core(payload: bytes) -> tuple[int, bytes]:
    """CORE：off u32 LE | 数据"""
    if len(payload) < 4:
        raise FrameError("CORE payload 不足 4 字节")
    (off,) = struct.unpack_from("<I", payload, 0)
    return off, payload[4:]


def build_core(off: int, data: bytes) -> bytes:
    return struct.pack("<I", off) + data


def seq_delta(last: int, seq: int) -> int:
    """seq 相对 last 前进了多少（u16 回绕）。1 = 正好下一帧；>1 = 中间丢了 delta-1 帧。
    返回值大于 32768 视为倒退（重复或旧帧）。"""
    return (seq - last) & 0xFFFF
