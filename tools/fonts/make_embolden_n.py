#!/usr/bin/env python3
"""把任意 TTF/OTF 的一小撮字符加粗，生成新字体（make_sans_embolden.py 的参数化版本，加粗算法共用它的 embolden）。
OTF（CFF 三次曲线）先转成 TrueType 二次曲线再加粗。只保留 CHARS 里的字符，去掉 hinting。

用法：python3 tools/fonts/make_embolden_n.py <源字体> <输出 ttf> <加粗量（字体单位）> <新字体名> <字符>
例：car_warn 的中粗车速（思源黑体 Normal，unitsPerEm 1000，笔画从约 0.11 加到 0.15 字高）
  python3 tools/fonts/make_embolden_n.py managed_components/lvgl__lvgl/scripts/built_in_font/SourceHanSansSC-Normal.otf \\
      tools/fonts/S3GateHeiMd.ttf 30 S3GateHeiMd "0123456789-"
派生字体按 OFL 改了名，不用原保留名。
"""
import os
import sys

from fontTools import subset
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.cu2quPen import Cu2QuPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from make_sans_embolden import embolden  # noqa: E402


def main():
    src, out, strength, fam, chars = sys.argv[1], sys.argv[2], int(sys.argv[3]), sys.argv[4], sys.argv[5]
    f = TTFont(src)
    opt = subset.Options()
    opt.hinting = False
    opt.layout_features = []
    opt.notdef_outline = True
    sub = subset.Subsetter(opt)
    sub.populate(text=chars)
    sub.subset(f)

    upm = f["head"].unitsPerEm
    gs = f.getGlyphSet()
    cmap = f.getBestCmap()
    order = f.getGlyphOrder()
    glyphs, metrics = {}, {}
    for name in order:
        pen = TTGlyphPen(None)
        gs[name].draw(Cu2QuPen(pen, upm / 1000, reverse_direction=("CFF " in f or "CFF2" in f)))
        g = pen.glyph()
        adv, _ = f["hmtx"][name]
        if g.numberOfContours > 0:
            g.coordinates[:] = embolden(list(g.coordinates), list(g.endPtsOfContours), strength)
        glyphs[name] = g
        metrics[name] = adv + strength

    hhea, os2 = f["hhea"], f["OS/2"]
    fb = FontBuilder(upm, isTTF=True)
    fb.setupGlyphOrder(order)
    fb.setupCharacterMap(cmap)
    fb.setupGlyf(glyphs)
    glyf = fb.font["glyf"]
    fb.setupHorizontalMetrics({n: (metrics[n], getattr(glyf[n], "xMin", 0) if glyf[n].numberOfContours else 0)
                               for n in order})
    fb.setupHorizontalHeader(ascent=hhea.ascent, descent=hhea.descent, lineGap=0)
    fb.setupNameTable({"familyName": fam, "styleName": "Regular"})
    fb.setupOS2(sTypoAscender=os2.sTypoAscender, sTypoDescender=os2.sTypoDescender, sTypoLineGap=0,
                usWinAscent=os2.usWinAscent, usWinDescent=os2.usWinDescent, usWeightClass=500, fsType=0)
    fb.setupPost()
    fb.save(out)
    print(out)


if __name__ == "__main__":
    main()
