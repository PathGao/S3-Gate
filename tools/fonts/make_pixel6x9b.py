#!/usr/bin/env python3
"""生成 S3GatePixelBold6x9.ttf：我们自己画的 6×9 粗笔点阵数字，给 car_digiclock 的时间用。

字形逐点画，所有数字按同一套笔画规则：竖笔 2 点宽、横笔 1 点高、
四角切掉一个点。冒号是 1 点宽的两段竖条（第 1–3 行、第 5–7 行），不是两个方点。
字符只有 0-9 和 :。

度量：每点 140 单位，unitsPerEm = 9 点 = 1260，基线在字底，没有下伸。
所以 lv_font_conv --size 9k 时每点 k px，字高 9k、行高 9k。表盘取 k = 7（字号 63）：
  数字：左右各空 1 点，步进 8 点 = 56 px。
  冒号：按像素放（只对 k = 7 是整数像素）：左空 4 px、墨 7 px、右空 5 px，步进 16 px。
用法：python3 tools/fonts/make_pixel6x9b.py  →  tools/fonts/S3GatePixelBold6x9.ttf
"""
import os

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen

D = 140          # 每点的字体单位；字号 63 时 1 px = 20 单位
PX = D // 7

G = {
    "0": [".####.", "##..##", "##..##", "##..##", "##..##", "##..##", "##..##", "##..##", ".####."],
    "1": ["..##..", ".###..", "####..", "..##..", "..##..", "..##..", "..##..", "..##..", "######"],
    "2": [".####.", "##..##", "....##", "...##.", "..##..", ".##...", "##....", "##....", "######"],
    "3": [".####.", "##..##", "....##", "....##", "..###.", "....##", "....##", "##..##", ".####."],
    "4": ["....##", "...###", "..####", ".##.##", "##..##", "######", "....##", "....##", "....##"],
    "5": ["######", "##....", "##....", "#####.", "....##", "....##", "....##", "##..##", ".####."],
    "6": [".####.", "##..##", "##....", "##....", "#####.", "##..##", "##..##", "##..##", ".####."],
    "7": ["######", "....##", "...##.", "...##.", "..##..", "..##..", ".##...", ".##...", ".##..."],
    "8": [".####.", "##..##", "##..##", "##..##", ".####.", "##..##", "##..##", "##..##", ".####."],
    "9": [".####.", "##..##", "##..##", "##..##", ".#####", "....##", "....##", "##..##", ".####."],
    ":": [".", "#", "#", "#", ".", "#", "#", "#", "."],
}
# (左边空白, 步进)，单位：字体单位
SPACING = {ch: (D, 8 * D) for ch in G}
SPACING[":"] = (4 * PX, 16 * PX)


def glyph(rows, x0):
    pen = TTGlyphPen(None)
    for r, line in enumerate(rows):
        y0, y1 = (8 - r) * D, (9 - r) * D
        c = 0
        while c < len(line):  # 一行里连着的点合成一个矩形，顺时针（TrueType 外轮廓方向）
            if line[c] != "#":
                c += 1
                continue
            e = c
            while e < len(line) and line[e] == "#":
                e += 1
            pen.moveTo((x0 + c * D, y0))
            pen.lineTo((x0 + c * D, y1))
            pen.lineTo((x0 + e * D, y1))
            pen.lineTo((x0 + e * D, y0))
            pen.closePath()
            c = e
    return pen.glyph()


def main():
    family = "S3GatePixelBold6x9"
    for ch, rows in G.items():
        assert len(rows) == 9 and len({len(r) for r in rows}) == 1, ch
    names = {ch: f"uni{ord(ch):04X}" for ch in G}
    order = [".notdef"] + [names[ch] for ch in G]
    glyphs = {".notdef": glyph([], 0)}
    glyphs.update({names[ch]: glyph(rows, SPACING[ch][0]) for ch, rows in G.items()})
    metrics = {".notdef": (8 * D, 0)}
    metrics.update({names[ch]: (SPACING[ch][1], SPACING[ch][0]) for ch in G})

    fb = FontBuilder(9 * D, isTTF=True)
    fb.setupGlyphOrder(order)
    fb.setupCharacterMap({ord(ch): names[ch] for ch in G})
    fb.setupGlyf(glyphs)
    fb.setupHorizontalMetrics(metrics)
    fb.setupHorizontalHeader(ascent=9 * D, descent=0, lineGap=0)
    fb.setupNameTable({"familyName": family, "styleName": "Regular"})
    fb.setupOS2(sTypoAscender=9 * D, sTypoDescender=0, sTypoLineGap=0,
                usWinAscent=9 * D, usWinDescent=0, sxHeight=9 * D, sCapHeight=9 * D, fsType=0)
    fb.setupPost()
    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), family + ".ttf")
    fb.save(out)
    print(out, len(G), "glyphs")


if __name__ == "__main__":
    main()
