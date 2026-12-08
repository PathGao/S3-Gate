#!/usr/bin/env python3
"""生成 S3GateSansMd.ttf：Liberation Sans Regular（OFL，LVGL 自带）加粗到中等字重，给 car_fuelring 的大百分数用。

表盘要的数字是中等粗细、圆顶 3、封口 4 的无衬线，比 Montserrat 窄。
Liberation Sans 的字形合适（3 的圆顶和中腰、4 的封口斜笔），只是笔画偏细
（笔画/字高 0.126，目标约 0.145）。这里照 FreeType 的 FT_Outline_EmboldenXY 把轮廓每个点沿角平分线外推，
笔画加粗 STRENGTH 单位，左边和底边不动，右边和顶边外扩，步进同步加宽。去掉 hinting（改了轮廓，原指令不再对）。
按 OFL，派生字体不能用保留名 Liberation，改名 S3GateSansMd。许可证见同目录 OFL-liberation.txt。

用法：python3 tools/fonts/make_sans_embolden.py  →  tools/fonts/S3GateSansMd.ttf
"""
import math
import os

from fontTools import subset
from fontTools.ttLib import TTFont

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "../../managed_components/lvgl__lvgl/src/libs/freetype/LiberationSans-Regular.ttf")
OUT = os.path.join(HERE, "S3GateSansMd.ttf")
CHARS = "0123456789-%. :"
STRENGTH = 36          # 加粗量（字体单位，unitsPerEm 2048）：字号 125 时约 2.2 px


def embolden(coords, ends, s):
    """FT_Outline_EmboldenXY 的 Python 版。TrueType 外轮廓顺时针。"""
    h = s / 2
    out = list(coords)
    start = 0
    for end in ends:
        pts = coords[start:end + 1]
        n = len(pts)

        def unit(a, b):
            dx, dy = b[0] - a[0], b[1] - a[1]
            l = math.hypot(dx, dy)
            return (dx / l, dy / l) if l else None

        for i in range(n):
            # 前后各找一条非零长度的边
            j = i
            while True:
                j = (j - 1) % n
                vin = unit(pts[j], pts[i])
                if vin or j == i:
                    break
            k = i
            while True:
                k = (k + 1) % n
                vout = unit(pts[i], pts[k])
                if vout or k == i:
                    break
            sx = sy = 0.0
            if vin and vout:
                d = vin[0] * vout[0] + vin[1] * vout[1]
                if d > -0.9375:
                    d += 1
                    sx, sy = -(vin[1] + vout[1]), vin[0] + vout[0]
                    q = -(vout[0] * vin[1] - vout[1] * vin[0])
                    if h * q <= h * d:
                        sx, sy = sx * h / d, sy * h / d
                    else:
                        sx, sy = sx * h / q, sy * h / q
            x, y = pts[i]
            out[start + i] = (round(x + h + sx), round(y + h + sy))
        start = end + 1
    return out


def main():
    f = TTFont(SRC)
    opt = subset.Options()
    opt.hinting = False
    opt.layout_features = []
    opt.name_IDs = ["*"]
    sub = subset.Subsetter(opt)
    sub.populate(text=CHARS)
    sub.subset(f)

    glyf, hmtx = f["glyf"], f["hmtx"]
    for name in f.getGlyphOrder():
        g = glyf[name]
        if g.isComposite():
            raise SystemExit(f"{name} 是组合字形，脚本没处理")
        adv, lsb = hmtx[name]
        if g.numberOfContours > 0:
            g.coordinates[:] = embolden(list(g.coordinates), list(g.endPtsOfContours), STRENGTH)
            g.recalcBounds(glyf)
            lsb = g.xMin
        hmtx[name] = (adv + STRENGTH, lsb)

    fam = "S3GateSansMd"
    for r in f["name"].names:
        if r.nameID in (1, 4, 16):
            r.string = fam
        elif r.nameID == 6:
            r.string = fam + "-Regular"
        elif r.nameID == 3:
            r.string = fam + ";derived from Liberation Sans 2.1.5"
    f["OS/2"].usWeightClass = 500
    f.save(OUT)
    print(OUT)


if __name__ == "__main__":
    main()
