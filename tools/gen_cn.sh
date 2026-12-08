#!/usr/bin/env bash
# 只重新生成中文字体（tools/gen_fonts.sh 里收 main/ 汉字的那几个），写到 <输出目录>。一般不直接跑，用 tools/regen_cn.sh。
# 依赖：node（npx 会临时装 lv_font_conv）。字体源文件用 LVGL 自带的（都是开源许可）：
#   Montserrat-Medium.ttf（数字）、Montserrat-Bold.ttf（粗体数字和刻度字，在 LVGL 的 tests 目录里）、SourceHanSansSC-Normal.otf（中文）、unscii-8.ttf（像素字）
# tools/fonts/ 里下载来的（OFL 许可，见同目录 OFL-*.txt）：NotoSansSC-Bold.otf（粗体中文），
#   RobotoCondensed-Bold/Black.ttf（窄体粗数字，从 google/fonts 的可变字体用 fontTools 切出 wght=700/900）。
# font_rc_*.c（Roboto Condensed Bold 数字）是从 OpenRide 固件 firmware/ui/fonts 拷来的，本脚本不生成也不覆盖。
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
out="${1:?用法：tools/gen_cn.sh <输出目录>}"
mkdir -p "$out"
out="$(cd "$out" && pwd)"
# 在仓库根目录用相对路径调用 lv_font_conv：生成文件头的 Opts 注释里不会出现本机绝对路径
cd "$root"
src="managed_components/lvgl__lvgl/scripts/built_in_font"
conv=${LV_FONT_CONV:-"npx -y lv_font_conv"}

gen() { # 名字 字号 bpp 字体文件 [lv_font_conv 的字符参数...]
    local name=$1 size=$2 bpp=$3 font=$4; shift 4
    $conv --no-compress --no-prefilter --format lvgl --lv-include lvgl.h --lv-font-name "$name" \
        --size "$size" --bpp "$bpp" --font "$font" "$@" -o "$out/$name.c"
    # 输出目录多半是临时目录，生成后搬进 main/fonts/：Opts 注释里的 -o 改写成最终位置
    sed -i.bak "s#-o $out/#-o main/fonts/#" "$out/$name.c" && rm -f "$out/$name.c.bak"
}

# 收集表盘和 main 顶层的 .c、.h 字符串里的非 ASCII 字符
cn=$(python3 -c '
import glob, re, sys
s = set()
for directory in sys.argv[1:]:
    for f in glob.glob(directory + "/*.c") + glob.glob(directory + "/*.h"):
        for lit in re.findall(r"\"((?:[^\"\\\n]|\\.)*)\"", open(f, encoding="utf-8").read()):
            s.update(c for c in lit if ord(c) > 0x7e)
print("".join(sorted(s)))' main/dials main)

T="tools/fonts"
gen font_cn_24 24 4 "$src/SourceHanSansSC-Normal.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cn_32 32 4 "$src/SourceHanSansSC-Normal.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cnb_24 24 4 "$T/NotoSansSC-Bold.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cnb_32 32 4 "$T/NotoSansSC-Bold.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cnb_10 10 4 "$T/NotoSansSC-Bold.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cnb_11 11 4 "$T/NotoSansSC-Bold.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cnb_12 12 4 "$T/NotoSansSC-Bold.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cnb_14 14 4 "$T/NotoSansSC-Bold.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cnb_16 16 4 "$T/NotoSansSC-Bold.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cnb_20 20 4 "$T/NotoSansSC-Bold.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cn_20 20 4 "$src/SourceHanSansSC-Normal.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cn_14 14 4 "$src/SourceHanSansSC-Normal.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cn_12 12 4 "$src/SourceHanSansSC-Normal.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cnm_14 14 4 "$T/NotoSansCJKsc-Medium.otf" -r 0x20-0x7e --symbols "$cn"
