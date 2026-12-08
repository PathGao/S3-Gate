# 把 RobotoCondensed-Bold.ttf 的字形整体右倾 10°，生成假斜体 RobotoCondensed-BoldSlant10.ttf（car_white 车速和转速用）。
# LVGL 软件渲染不支持 skew，所以在字体里先斜好。用法：python3 tools/fonts/make_slant.py
import math, os
from fontTools.ttLib import TTFont
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.pens.transformPen import TransformPen
d = os.path.dirname(os.path.abspath(__file__))
f = TTFont(os.path.join(d, 'RobotoCondensed-Bold.ttf'))
gs = f.getGlyphSet(); glyf = f['glyf']; k = math.tan(math.radians(10))
for name in f.getGlyphOrder():
    pen = TTGlyphPen(gs)
    gs[name].draw(TransformPen(pen, (1, 0, k, 1, 0, 0)))
    glyf[name] = pen.glyph()
f['post'].italicAngle = -10
f.save(os.path.join(d, 'RobotoCondensed-BoldSlant10.ttf'))
