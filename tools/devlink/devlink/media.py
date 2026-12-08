"""语音：G.711 μ-law 8 kHz → 16 bit PCM 16 kHz WAV，再交给 whisper-cli 转写。

Python 3.13 起没有 audioop，这里自己查表解码；8→16 kHz 用线性插值，whisper 要 16 kHz。
"""

from __future__ import annotations

import shutil
import subprocess
import wave
from array import array
from pathlib import Path


def _ulaw_table() -> list[int]:
    t = []
    for i in range(256):
        u = ~i & 0xFF
        sign = u & 0x80
        exp = (u >> 4) & 0x07
        mant = u & 0x0F
        mag = ((mant << 3) + 0x84) << exp
        mag -= 0x84
        t.append(-mag if sign else mag)
    return t


ULAW = _ulaw_table()
ULAW_SILENCE = 0xFF  # 解码为 0


def ulaw_to_wav16k(ulaw: bytes, out: Path) -> int:
    """写 16 kHz 单声道 16 bit WAV，返回时长毫秒。"""
    pcm8 = [ULAW[b] for b in ulaw]
    up = array("h")
    n = len(pcm8)
    for i, s in enumerate(pcm8):
        up.append(s)
        nxt = pcm8[i + 1] if i + 1 < n else s
        up.append((s + nxt) // 2)
    out.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(out), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(16000)
        w.writeframes(up.tobytes())
    return n * 1000 // 8000


def find_whisper(cli: str) -> str | None:
    p = Path(cli).expanduser()
    if p.is_absolute():
        return str(p) if p.exists() else None
    return shutil.which(cli)


def transcribe(wav: Path, cli: str, model: Path | None, lang: str, timeout: int = 180) -> tuple[str, str]:
    """返回 (状态, 文字)。状态：done / no_whisper / error:原因。"""
    exe = find_whisper(cli)
    if not exe:
        return "no_whisper", ""
    if not model or not model.exists():
        return "error:模型文件不存在 " + str(model), ""
    try:
        r = subprocess.run(
            [exe, "-m", str(model), "-l", lang, "-nt", "-np", "-f", str(wav)],
            capture_output=True,
            text=True,
            timeout=timeout,
        )
    except subprocess.TimeoutExpired:
        return "error:whisper 超时", ""
    if r.returncode != 0:
        return f"error:whisper 退出码 {r.returncode} {r.stderr.strip()[-200:]}", ""
    text = " ".join(ln.strip() for ln in r.stdout.splitlines() if ln.strip())
    return "done", text
