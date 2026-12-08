# 从可变字体切一个固定字重，并只留指定字符（先子集再切实例，省内存）。依赖 fontTools。
# 用法：python3 make_wght_subset.py <可变字体> <wght> <输出.ttf> <字符>
# NotoSansSC-Black-sub.ttf（car_glow 的 km/h）就是这样切的：
#   python3 tools/fonts/make_wght_subset.py <Noto Sans SC 可变字体 NotoSansSC.ttf，2.004> 900 tools/fonts/NotoSansSC-Black-sub.ttf "km/h "
# 输出文件头里的时间戳每次不同，但 lv_font_conv 生成的 font_cnk_16.c 一样。
import sys
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer
from fontTools import subset

src, w, out, chars = sys.argv[1], int(sys.argv[2]), sys.argv[3], sys.argv[4]
f = TTFont(src)
opts = subset.Options()
opts.layout_features = ['*']
s = subset.Subsetter(opts)
s.populate(text=chars)
s.subset(f)
f = instancer.instantiateVariableFont(f, {'wght': w})
f.save(out)
