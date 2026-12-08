"""崩溃转储的格式：固件传的是 coredump 分区里的整段（core_dump_header_t + ELF + 校验），不是裸 ELF。

样本按 ESP-IDF 5.5.2 core_dump_flash.c / esp_core_dump_types.h 的头格式构造（sim.flash_core），不是真机数据。
"""

from __future__ import annotations

import struct
import subprocess
import sys
import textwrap
import zlib

import pytest

from conftest import write_config
from devlink import config as cfgmod
from devlink import coredump, store
from devlink.sim import flash_core

# 最小的 ELF32 小端 core：ET_CORE、EM_XTENSA(94)，一个 4 字节的 PT_LOAD 段
MIN_CORE_ELF = (b"\x7fELF\x01\x01\x01" + bytes(9)
                + struct.pack("<HHIIIIIHHHHHH", 4, 94, 1, 0, 52, 0, 0, 52, 32, 1, 40, 0, 0)
                + struct.pack("<8I", 1, 84, 0x3FC80000, 0x3FC80000, 4, 4, 6, 4)
                + b"\xde\xad\xbe\xef")


def test_flash_core_layout():
    img = flash_core(MIN_CORE_ELF + b"\x01")  # 不是 4 的倍数：ELF 后面补齐再放 CRC
    data_len, ver, _, _, _, chip_rev = struct.unpack_from("<6I", img)
    assert data_len == len(img) == 24 + len(MIN_CORE_ELF) + 4 + 4
    assert ver == 0x00090102 and chip_rev == 0
    assert img[24:-4] == MIN_CORE_ELF + b"\x01\0\0\0"
    assert struct.unpack("<I", img[-4:])[0] == zlib.crc32(img[:-4])


def _idf_python():
    class C:  # find_python 只看 coredump_python
        coredump_python = None
    return coredump.find_python(C())


@pytest.mark.skipif(_idf_python() is None, reason="本机没有 ESP-IDF 的 python 环境（esp_coredump）")
def test_real_esp_coredump_loader_reads_flash_image(tmp_path):
    """用 ESP-IDF 自带的 esp_coredump 的加载器读样本：认出 ESP32-S3、校验 CRC、取出里面的 ELF。"""
    good, bad = tmp_path / "good.core", tmp_path / "bad.core"
    img = flash_core(MIN_CORE_ELF + b"\x01")  # 带对齐填充
    good.write_bytes(img)
    bad.write_bytes(img[:-1] + bytes([img[-1] ^ 0xFF]))
    code = textwrap.dedent("""
        import sys
        from esp_coredump.corefile.loader import ESPCoreDumpFileLoader, get_core_file_format
        p = sys.argv[1]
        print("format", get_core_file_format(p))
        ld = ESPCoreDumpFileLoader(p, False)
        print("target", ld.target)
        ld.create_corefile()
        print("elf", open(ld.core_elf_file, "rb").read().hex())
    """)
    r = subprocess.run([str(_idf_python()), "-c", code, str(good)], capture_output=True, text=True, timeout=60)
    assert r.returncode == 0, r.stderr
    assert "format raw" in r.stdout and "target esp32s3" in r.stdout
    elf_out = r.stdout.split("elf ", 1)[1].strip()
    assert elf_out.startswith("7f454c46") and "deadbeef" in elf_out  # 取出的是里面那个 ELF（加载器会补一个芯片版本的 note 段）
    r = subprocess.run([str(_idf_python()), "-c", code, str(bad)], capture_output=True, text=True, timeout=60)
    assert r.returncode != 0 and "CRC" in (r.stdout + r.stderr)


# 假的 esp_coredump：照 esp-coredump 1.17 处理 --core-format 的方式（elf 按裸 ELF 读；raw/auto 先剥分区头、核 CRC），
# 通过后打一段固定调用栈
FAKE_ESP = textwrap.dedent('''\
    #!{py}
    import struct, sys, zlib
    a = sys.argv[1:]
    fmt = a[a.index("--core-format") + 1] if "--core-format" in a else "auto"
    data = open(a[a.index("--core") + 1], "rb").read()
    if fmt == "auto":
        fmt = "elf" if data.startswith(b"\\x7fELF") else "raw"
    if fmt == "elf":
        if not data.startswith(b"\\x7fELF"):
            print("ELF magic mismatch: not an ELF file", file=sys.stderr); sys.exit(1)
    elif fmt == "raw":
        n, ver = struct.unpack_from("<II", data)
        if ver & 0xFFFF != 0x0102 or n != len(data) or zlib.crc32(data[:-4]) != struct.unpack("<I", data[-4:])[0]:
            print("Invalid core dump", file=sys.stderr); sys.exit(1)
    else:
        sys.exit(2)
    print("#0  0x42001234 in uk_draw (p=0x0) at main/uk.c:120")
    print("#1  0x42005678 in dial_refresh () at main/dial.c:88")
''')


def test_parse_hands_flash_image_to_esp_coredump(tmp_path):
    fake = tmp_path / "fake_esp.py"
    fake.write_text(FAKE_ESP.format(py=sys.executable))
    fake.chmod(0o755)
    cfg = cfgmod.load(write_config(tmp_path / "home", 1, 1, f'[coredump]\npython = "{fake}"\n'))
    conn = store.connect(cfg.db)
    elf = tmp_path / "app.elf"
    elf.write_bytes(b"\x7fELF app")
    conn.execute("INSERT INTO elfs(sha16, path) VALUES(?,?)", ("1234567890abcdef", str(elf)))
    core = tmp_path / "x.core"
    core.write_bytes(flash_core(MIN_CORE_ELF))
    status, summary, detail = coredump.parse(cfg, conn, core, "1234567890abcdef")
    assert status == "parsed", summary
    assert "uk_draw" in summary
    conn.close()


# ---------- 转储里自带的固件 sha（ESP_CORE_DUMP_INFO 注释）----------

def note(name: bytes, n_type: int, desc: bytes) -> bytes:
    nm = name + b"\0"
    return (struct.pack("<3I", len(nm), len(desc), n_type) + nm + bytes(-len(nm) % 4)
            + desc + bytes(-len(desc) % 4))


def core_elf_with_sha(sha: str) -> bytes:
    """ELF32 core：一个 PT_NOTE 段（先放一条别的注释，再放 ESP_CORE_DUMP_INFO）+ 一个 4 字节 PT_LOAD。
    desc 同 ESP-IDF core_dump_elf.c 的 core_dump_elf_version_info_t：version u32 + 66 字节 sha 字符串（NUL 补齐）"""
    notes = note(b"CORE", 1, bytes(8)) + note(b"ESP_CORE_DUMP_INFO", 8266,
                                               struct.pack("<I", 0x0102) + sha.encode().ljust(66, b"\0"))
    phoff, n = 52, 2
    data_off = phoff + 32 * n
    hdr = (b"\x7fELF\x01\x01\x01" + bytes(9)
           + struct.pack("<HHIIIIIHHHHHH", 4, 94, 1, 0, phoff, 0, 0, 52, 32, n, 40, 0, 0))
    ph = (struct.pack("<8I", 4, data_off, 0, 0, len(notes), len(notes), 0, 4)
          + struct.pack("<8I", 1, data_off + len(notes), 0x3FC80000, 0x3FC80000, 4, 4, 6, 4))
    return hdr + ph + notes + b"\xde\xad\xbe\xef"


def test_dump_fw_reads_esp_info_note():
    assert coredump.dump_fw(flash_core(core_elf_with_sha("1a2b3c4d5"))) == "1a2b3c4d5"
    assert coredump.dump_fw(flash_core(core_elf_with_sha("ABCDEF0123456789" * 4))) == "abcdef0123456789" * 4
    assert coredump.dump_fw(flash_core(MIN_CORE_ELF)) is None          # 没有这条注释
    assert coredump.dump_fw(b"garbage" * 10) is None                   # 不是转储
    assert coredump.dump_fw(flash_core(core_elf_with_sha("1a2b3c4d5"))[:80]) is None   # 截断


@pytest.mark.skipif(_idf_python() is None, reason="本机没有 ESP-IDF 的 python 环境（esp_coredump）")
def test_dump_fw_agrees_with_esp_coredump(tmp_path):
    """ESP-IDF 自带的 esp_coredump 从同一份样本读出的 ESP_CORE_DUMP_INFO 和我们读的一样"""
    p = tmp_path / "s.core"
    p.write_bytes(flash_core(core_elf_with_sha("1a2b3c4d5")))
    code = textwrap.dedent("""
        import sys
        from esp_coredump.corefile.loader import ESPCoreDumpFileLoader
        from esp_coredump.corefile.elf import ESPCoreDumpElfFile
        ld = ESPCoreDumpFileLoader(sys.argv[1], False)
        ld.create_corefile()
        e = ESPCoreDumpElfFile(ld.core_elf_file, e_machine=94)
        for seg in e.note_segments:
            for s in seg.note_secs:
                if s.name == b"ESP_CORE_DUMP_INFO" and s.type == ESPCoreDumpElfFile.PT_ESP_INFO:
                    print("sha", s.desc[4:4 + 64].rstrip(b"\\0").decode())
    """)
    r = subprocess.run([str(_idf_python()), "-c", code, str(p)], capture_output=True, text=True, timeout=60)
    assert r.returncode == 0, r.stderr
    assert "sha 1a2b3c4d5" in r.stdout


def test_fw_match_prefix():
    assert coredump.fw_match("1a2b3c4d5", "1a2b3c4d5e6f7a8b")      # 固件 9 位 vs 登记 16 位
    assert coredump.fw_match("1A2B3C4D5E6F7A8B", "1a2b3c4d5")
    assert not coredump.fw_match("1a2b3c4d6", "1a2b3c4d5e6f7a8b")
    assert not coredump.fw_match("1a2b3c4", "1a2b3c4d5e6f7a8b")      # 不到 8 位不认
    assert not coredump.fw_match("", "1a2b3c4d5") and not coredump.fw_match(None, "1a2b3c4d5")


def test_lookup_elf_by_9_char_fw(tmp_path):
    cfg = cfgmod.load(write_config(tmp_path / "home", 1, 1))
    conn = store.connect(cfg.db)
    elf = tmp_path / "app.elf"
    elf.write_bytes(b"\x7fELF app")
    conn.execute("INSERT INTO elfs(sha16, path, reg_ts) VALUES(?,?,?)", ("1a2b3c4d5e6f7a8b", str(elf), 1.0))
    assert coredump.lookup_elf(conn, "1a2b3c4d5") == elf
    assert coredump.lookup_elf(conn, "9a2b3c4d5") is None
    conn.close()
