#!/usr/bin/env python3
"""把一个 TTF 的字形整体右倾任意角度，生成假斜体（make_slant.py 的参数化版本）。
LVGL 软件渲染不支持 skew，所以在字体里先斜好。以基线为轴斜切，步进不变，左边距按新轮廓重算。

用法：python3 tools/fonts/make_slant_n.py <源 ttf> <输出 ttf> <角度°>
例：car_bluearc 的斜体车速
  python3 tools/fonts/make_slant_n.py managed_components/lvgl__lvgl/tests/src/test_files/fonts/Montserrat-Bold.ttf \\
      tools/fonts/Montserrat-BoldSlant12.ttf 12
"""
import math
import sys

from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont


def main():
    src, out, deg = sys.argv[1], sys.argv[2], float(sys.argv[3])
    f = TTFont(src)
    gs = f.getGlyphSet()
    glyf, hmtx = f["glyf"], f["hmtx"]
    k = math.tan(math.radians(deg))
    new = {}
    for name in f.getGlyphOrder():   # 先全部画完再替换：组合字形引用的部件还要按原样取
        pen = TTGlyphPen(gs)
        gs[name].draw(TransformPen(pen, (1, 0, k, 1, 0, 0)))
        new[name] = pen.glyph()
    for name, g in new.items():
        glyf[name] = g
        g.recalcBounds(glyf)
        adv, _ = hmtx[name]
        hmtx[name] = (adv, g.xMin if g.numberOfContours else 0)
    for t in ("fpgm", "prep", "cvt ", "hdmx", "LTSH", "VDMX"):   # 斜过的轮廓配不上原来的 hinting
        if t in f:
            del f[t]
    f["post"].italicAngle = -deg
    f.save(out)
    print(out)


if __name__ == "__main__":
    main()
