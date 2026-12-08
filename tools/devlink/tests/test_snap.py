"""截屏：固件 dl_snap.c 打的包，Mac 这边 media.py 解得一模一样；bridge 拼块、写 PNG、缺块照样出图。"""

from __future__ import annotations

import json
import shutil
import struct
import subprocess
import zlib

import pytest

from conftest import DEVLINK_DIR
from devlink import media, proto
from test_bridge import br  # noqa: F401  （fixture）

REPO = DEVLINK_DIR.parents[1]
W = 466


def pattern(x: int, y: int) -> int:
    """有大片纯色也有逐点变化的测试图（RGB565）"""
    if y < 200:
        return 0x07E0 if x < 300 else 0xF800
    return ((x * 7 + y * 3) & 31) << 11 | ((x ^ y) & 63) << 5 | (y & 31)


def avg4(a, b, c, d):
    r = ((a >> 11) + (b >> 11) + (c >> 11) + (d >> 11) + 2) // 4
    g = (((a >> 5) & 63) + ((b >> 5) & 63) + ((c >> 5) & 63) + ((d >> 5) & 63) + 2) // 4
    bl = ((a & 31) + (b & 31) + (c & 31) + (d & 31) + 2) // 4
    return r << 11 | g << 5 | bl


def expected() -> list[int]:
    h = W // 2
    return [avg4(pattern(2 * x, 2 * y), pattern(2 * x + 1, 2 * y), pattern(2 * x, 2 * y + 1), pattern(2 * x + 1, 2 * y + 1))
            for y in range(h) for x in range(h)]


def encode(px: list[int]) -> bytes:
    """和固件同一个行程编码（只给 bridge 测试造数据用；格式是否一致由 test_firmware_pack_decodes 拿真固件代码核）"""
    out = bytearray()
    i = 0
    while i < len(px):
        n = 1
        while i + n < len(px) and px[i + n] == px[i] and n < 255:
            n += 1
        out += bytes((n, px[i] & 0xFF, px[i] >> 8))
        i += n
    return bytes(out)


def png_pixels(path) -> tuple[int, int, bytes]:
    data = path.read_bytes()
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    w, h = struct.unpack(">II", data[16:24])
    i, idat = 8, b""
    while i < len(data):
        (n,) = struct.unpack(">I", data[i:i + 4])
        t = data[i + 4:i + 8]
        if t == b"IDAT":
            idat += data[i + 8:i + 8 + n]
        i += 12 + n
    return w, h, zlib.decompress(idat)


@pytest.mark.skipif(not shutil.which("cc"), reason="没有 C 编译器")
def test_firmware_pack_decodes(tmp_path):
    src = tmp_path / "snap_main.c"
    src.write_text(
        '#include <stdio.h>\n#include <stdlib.h>\n#include "dl_snap.h"\n'
        f"static unsigned short pat(int x, int y) {{ if (y < 200) return x < 300 ? 0x07E0 : 0xF800; "
        f"return (unsigned short)((((x * 7 + y * 3) & 31) << 11) | (((x ^ y) & 63) << 5) | (y & 31)); }}\n"
        f"int main(void) {{ static uint16_t fb[{W} * {W}]; for (int y = 0; y < {W}; y++) for (int x = 0; x < {W}; x++) "
        f"fb[y * {W} + x] = pat(x, y);\n"
        f"  static uint8_t out[DL_SNAP_CAP({W})]; size_t n = dl_snap_pack(fb, {W}, out, sizeof out);\n"
        "  fwrite(out, 1, n, stdout); return n == 0; }\n"
    )
    exe = tmp_path / "snap_main"
    subprocess.run(["cc", "-I", str(REPO / "components/devlink"), str(src), str(REPO / "components/devlink/dl_snap.c"),
                    "-o", str(exe)], check=True)
    packed = subprocess.run([str(exe)], capture_output=True, check=True).stdout
    px, got = media.unpack_rle565(packed, W // 2, W // 2)
    assert got == (W // 2) ** 2
    assert px == expected()
    assert packed == encode(expected())


def test_bridge_snap_to_png(br):  # noqa: F811
    px = expected()
    data = encode(px)
    h = W // 2
    for off in range(0, len(data), 200):
        br.up("D1", proto.SNAP, proto.build_audio(5, off, data[off:off + 200]))
    br.up("D1", proto.SNAP_END, json.dumps({"id": 5, "bytes": len(data), "w": h, "h": h, "fmt": "rle565"}).encode())
    r = br.db.execute("SELECT * FROM snaps").fetchone()
    assert r["snap_id"] == 5 and r["missing"] == 0 and r["w"] == h
    assert br.db.execute("SELECT COUNT(*) FROM snap_chunks").fetchone()[0] == 0
    from pathlib import Path

    w2, h2, raw = png_pixels(Path(r["path"]))
    assert (w2, h2) == (h, h)
    # 第一行第一个像素：纯绿 0x07E0 → (0, 255, 0)
    assert raw[0] == 0 and raw[1:4] == bytes((0, 255, 0))


def test_bridge_snap_missing_chunk_still_png(br):  # noqa: F811
    data = encode(expected())
    h = W // 2
    for off in range(0, len(data), 200):
        if off == 400:
            continue  # 丢一块
        br.up("D1", proto.SNAP, proto.build_audio(6, off, data[off:off + 200]))
    br.up("D1", proto.SNAP_END, json.dumps({"id": 6, "bytes": len(data), "w": h, "h": h, "fmt": "rle565"}).encode())
    r = br.db.execute("SELECT * FROM snaps").fetchone()
    assert r["missing"] == 200
    assert br.db.execute("SELECT missing FROM gaps WHERE kind='snap'").fetchone()[0] == 200


def test_bridge_snap_bad_header_dropped(br):  # noqa: F811
    br.up("D1", proto.SNAP, proto.build_audio(7, 0, b"\x01\x00\x00"))
    br.up("D1", proto.SNAP_END, json.dumps({"id": 7, "bytes": 999_999, "w": 233, "h": 233, "fmt": "rle565"}).encode())
    assert br.db.execute("SELECT COUNT(*) FROM snaps").fetchone()[0] == 0
    assert br.db.execute("SELECT COUNT(*) FROM snap_chunks").fetchone()[0] == 0
    j = json.loads(br.db.execute("SELECT json FROM events WHERE ev='_oversize'").fetchone()[0])
    assert j["kind"] == "snap"
