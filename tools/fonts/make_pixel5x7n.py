#!/usr/bin/env python3
"""更紧的 5x7 点阵字：字形和点距同 tools/fonts/make_pixel5x7.py（每点 128 单位，字号 8k 时每点 k px），
只把步进从 6 点改成「5 点字宽 + 1 px 间隔」，按目标字号算成整数像素。

等宽，所有字（含 I、空格、标点）步进相同。三个字号的步进：3 px 点步进 16，2 px 点步进 11，1 px 点步进 5。
用法：python3 make_pixel5x7n.py  →  同目录 S3GatePixel5x7N24.ttf（步进 16 px@24）、S3GatePixel5x7N16.ttf（步进 11 px@16）、S3GatePixel5x7N8.ttf（步进 5 px@8）
"""
import importlib.util, os
here = os.path.dirname(os.path.abspath(__file__))
src = os.path.join(here, "make_pixel5x7.py")
spec = importlib.util.spec_from_file_location("p5", src)
p5 = importlib.util.module_from_spec(spec); spec.loader.exec_module(p5)
from fontTools.fontBuilder import FontBuilder
D = p5.D

def build(size, step_px, family):
    G = p5.G
    adv_units = round(step_px * 8 * D / size)  # 字号 size 时步进 step_px
    names = {ch: "space" if ch == " " else f"uni{ord(ch):04X}" for ch in G}
    order = [".notdef"] + [names[ch] for ch in G]
    glyphs = {".notdef": p5.glyph([])}
    glyphs.update({names[ch]: p5.glyph(rows, 5) for ch, rows in G.items()})
    metrics = {}
    for n, g in glyphs.items():
        g.recalcBounds(None)
        metrics[n] = (adv_units, getattr(g, "xMin", 0) if g.numberOfContours else 0)
    fb = FontBuilder(8 * D, isTTF=True)
    fb.setupGlyphOrder(order)
    fb.setupCharacterMap({ord(ch): names[ch] for ch in G})
    fb.setupGlyf(glyphs)
    fb.setupHorizontalMetrics(metrics)
    fb.setupHorizontalHeader(ascent=7 * D, descent=-1 * D, lineGap=0)
    fb.setupNameTable({"familyName": family, "styleName": "Regular"})
    fb.setupOS2(sTypoAscender=7 * D, sTypoDescender=-1 * D, sTypoLineGap=0,
                usWinAscent=7 * D, usWinDescent=1 * D, sxHeight=5 * D, sCapHeight=7 * D, fsType=0)
    fb.setupPost(isFixedPitch=1)
    out = os.path.join(here, family + ".ttf")
    fb.save(out)
    print(out, adv_units, "units =", adv_units * size / (8 * D), "px")

build(24, 16, "S3GatePixel5x7N24")
build(16, 11, "S3GatePixel5x7N16")
build(8, 5, "S3GatePixel5x7N8")   # 页脚试验：1 px 点、步进 5（字间无空隙）
