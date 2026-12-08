#!/usr/bin/env bash
# 生成 main/fonts/ 下的子集字体。表盘或系统界面里加了新汉字后重跑一次。
# 两个大字体源文件不随仓库提供，重跑前先从 Noto CJK 官方仓库下载到 tools/fonts/（OFL 1.1，版本 2.004）：
#   NotoSansSC-Bold.otf        https://github.com/notofonts/noto-cjk/raw/main/Sans/SubsetOTF/SC/NotoSansSC-Bold.otf
#   NotoSansCJKsc-Medium.otf   https://github.com/notofonts/noto-cjk/raw/main/Sans/OTF/SimplifiedChinese/NotoSansCJKsc-Medium.otf
# 依赖：node（npx 会临时装 lv_font_conv）。字体源文件用 LVGL 自带的（都是开源许可）：
#   Montserrat-Medium.ttf（数字）、Montserrat-Bold.ttf（粗体数字和刻度字，在 LVGL 的 tests 目录里）、SourceHanSansSC-Normal.otf（中文）、unscii-8.ttf（像素字）
# tools/fonts/ 里下载来的（OFL 许可，见同目录 OFL-*.txt）：NotoSansSC-Bold.otf（粗体中文），
#   RobotoCondensed-Bold/Black.ttf（窄体粗数字，从 google/fonts 的可变字体用 fontTools 切出 wght=700/900）。
# font_rc_*.c（Roboto Condensed Bold 数字）是从 OpenRide 固件 firmware/ui/fonts 拷来的，本脚本不生成也不覆盖。
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
# 在仓库根目录用相对路径调用 lv_font_conv：生成文件头的 Opts 注释里不会出现本机绝对路径
cd "$root"
src="managed_components/lvgl__lvgl/scripts/built_in_font"
out="main/fonts"
conv=${LV_FONT_CONV:-"npx -y lv_font_conv"}
mkdir -p "$out"

gen() { # 名字 字号 bpp 字体文件 [lv_font_conv 的字符参数...]
    local name=$1 size=$2 bpp=$3 font=$4; shift 4
    $conv --no-compress --no-prefilter --format lvgl --lv-include lvgl.h --lv-font-name "$name" \
        --size "$size" --bpp "$bpp" --font "$font" "$@" -o "$out/$name.c"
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

M="$src/Montserrat-Medium.ttf"
gen font_num_150 150 4 "$M" --symbols "0123456789-"
gen font_num_96 96 4 "$M" --symbols "0123456789-.:"
gen font_num_64 64 4 "$M" --symbols "0123456789-.:PRND"
B="managed_components/lvgl__lvgl/tests/src/test_files/fonts/Montserrat-Bold.ttf"
gen font_mb_120 120 4 "$B" --symbols "0123456789-"
gen font_mb_56 56 4 "$B" --symbols "0123456789-.:°%PRNDV "
gen font_mb_44 44 4 "$B" --symbols "0123456789-.:°%PRNDV "
gen font_mb_28 28 4 "$B" -r 0x20-0x7e --symbols "°"
gen font_mb_20 20 4 "$B" -r 0x20-0x7e --symbols "°"
gen font_gps_mb_12 12 4 "$B" -r 0x20-0x7e   # 只给 moto_gps 的日期行
gen font_cn_24 24 4 "$src/SourceHanSansSC-Normal.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cn_32 32 4 "$src/SourceHanSansSC-Normal.otf" -r 0x20-0x7e --symbols "$cn"
T="tools/fonts"
gen font_cnb_24 24 4 "$T/NotoSansSC-Bold.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cnb_32 32 4 "$T/NotoSansSC-Bold.otf" -r 0x20-0x7e --symbols "$cn"
gen font_whiteface_39 39 4 "$T/NotoSansCJKsc-Medium.otf" --symbols "012345678"   # 只给 car_whiteface 的刻度数字
for s in 64 80 120; do
    gen font_rcb_$s $s 4 "$T/RobotoCondensed-Bold.ttf" --symbols " -./0123456789:"
done
for s in 8 12 16 24 32 40 48 56; do
    gen font_px_$s $s 1 "$src/unscii-8.ttf" -r 0x20-0x7e
done
gen font_px_96 96 1 "$src/unscii-8.ttf" --symbols "0123456789-.:"
# 汽车表盘的字。S3GateWide 是 Orbitron 切出的固定字重（OFL，按保留名改名）
LA="managed_components/lvgl__lvgl/examples/libs/freetype/Lato-Regular.ttf"
gen font_sw_110 110 4 "$T/S3GateWide-500.ttf" --symbols "0123456789-"
gen font_sw_20 20 4 "$T/S3GateWide-450.ttf" --symbols "km/h"
gen font_bc_30 30 4 "$T/BarlowCondensed-Bold.ttf" --symbols "0123456789"
gen font_rcb_30 30 4 "$T/RobotoCondensed-Bold.ttf" --symbols "0123456789-"
gen font_lato_88 88 4 "$LA" --symbols "0123456789-"
gen font_lato_60 60 4 "$LA" --symbols "0123456789.km"
gen font_mb_70 70 4 "$B" --symbols "0123456789-PRND"
# 小号中文：表盘里的小标签
gen font_cnb_10 10 4 "$T/NotoSansSC-Bold.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cnb_11 11 4 "$T/NotoSansSC-Bold.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cnb_12 12 4 "$T/NotoSansSC-Bold.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cnb_14 14 4 "$T/NotoSansSC-Bold.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cnb_16 16 4 "$T/NotoSansSC-Bold.otf" -r 0x20-0x7e --symbols "$cn"
gen font_bc_140 140 4 "$T/BarlowCondensed-Bold.ttf" --symbols "0123456789-"
gen font_bc_40 40 4 "$T/BarlowCondensed-Bold.ttf" --symbols "0123456789.-"
gen font_mm_10 10 4 "$src/Montserrat-Medium.ttf" --symbols "0123456789"
gen font_cnb_20 20 4 "$T/NotoSansSC-Bold.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cn_20 20 4 "$src/SourceHanSansSC-Normal.otf" -r 0x20-0x7e --symbols "$cn"
gen font_rcb_20 20 4 "$T/RobotoCondensed-Bold.ttf" --symbols "0123456789:%-"
gen font_rcb_21 21 4 "$T/RobotoCondensed-Bold.ttf" --symbols "0123456789.:- km/h"
# Montserrat-ExtraBold.ttf 由 Montserrat[wght].ttf 用 fontTools instancer 切 wght=800
gen font_mxb_20 20 4 "$T/Montserrat-ExtraBold.ttf" --symbols "0123456789.-VJDM"
gen font_rcbk_20 20 4 "$T/RobotoCondensed-Black.ttf" --symbols "0123456789.-V"
# 新表盘的超大车速
gen font_mxb_208 208 4 "$T/Montserrat-ExtraBold.ttf" --symbols "0123456789-"
gen font_sw_180 180 4 "$T/S3GateWide-500.ttf" --symbols "0123456789-"
gen font_mxb_16 16 4 "$T/Montserrat-ExtraBold.ttf" --symbols "0123456789-KM/HPRND"
gen font_cn_14 14 4 "$src/SourceHanSansSC-Normal.otf" -r 0x20-0x7e --symbols "$cn"
gen font_cn_12 12 4 "$src/SourceHanSansSC-Normal.otf" -r 0x20-0x7e --symbols "$cn"
# 假斜体：tools/fonts/make_slant.py 把 Roboto Condensed Bold 右倾 10°
gen font_rcbi_130 130 4 "$T/RobotoCondensed-BoldSlant10.ttf" --symbols "0123456789-"
gen font_rcbi_46 46 4 "$T/RobotoCondensed-BoldSlant10.ttf" --symbols "0123456789-"
# 5×7 点阵窄像素字：tools/fonts/make_pixel5x7.py 画的。字号 8k 时每点 k px，大写字高 7k，步进 6k
P5="$T/S3GatePixel5x7.ttf"
for s in 8 16 24 32 40; do
    gen font_p5_$s $s 1 "$P5" -r 0x20-0x7e --symbols "°"
done
gen font_p5_56 56 1 "$P5" --symbols "0123456789-°"
gen font_p5_88 88 1 "$P5" --symbols "0123456789-°"
gen font_p4_40 40 1 "$T/S3GatePixel4x7.ttf" --symbols "0123456789-°"
# 收紧字距的 5×7（tools/fonts/make_pixel5x7n.py）：点不变，步进 16/11/5 px，给天气页用
for s in 24 16 8; do
    gen font_p5n_$s $s 1 "$T/S3GatePixel5x7N$s.ttf" -r 0x20-0x7e --symbols "°"
done
# car_fuelring 的大百分数：Liberation Sans（OFL，LVGL 自带）加粗到中等字重，tools/fonts/make_sans_embolden.py 生成
gen font_smd_122 122 4 "$T/S3GateSansMd.ttf" --symbols "0123456789-"
# car_digiclock 的时间：6×9 粗笔点阵数字（tools/fonts/make_pixel6x9b.py 画的），字号 63 = 每点 7 px
gen font_p6b_63 63 1 "$T/S3GatePixelBold6x9.ttf" --symbols "0123456789:"
# car_bluearc 的斜体：Montserrat Bold 右倾 12°（tools/fonts/make_slant_n.py "$B" tools/fonts/Montserrat-BoldSlant12.ttf 12）
MI="$T/Montserrat-BoldSlant12.ttf"
gen font_mbi_120 120 4 "$MI" --symbols "0123456789-"
gen font_mbi_128 128 4 "$MI" --symbols "0123456789-"
gen font_mbi_40 40 4 "$MI" --symbols "0123456789- km/h"
gen font_mbi_20 20 4 "$MI" --symbols "0123456789- km/h"
# car_subdial 的大车速：Montserrat-SemiBold.ttf 由 Montserrat[wght].ttf 用 fontTools instancer 切 wght=600
gen font_ms6_105 105 4 "$T/Montserrat-SemiBold.ttf" --symbols "0123456789-"
# car_nightclock 的表盘数字
gen font_nsb_38 38 4 "$T/NotoSansSC-Bold.otf" --symbols "0123456789"
# car_bars：S3GateWide-900 是 Orbitron[wght] 用 fontTools instancer 切 wght=900（按 OFL 保留名改名）
gen font_sw9_185 185 4 "$T/S3GateWide-900.ttf" --symbols "0123456789-"
gen font_mbi_32 32 4 "$MI" --symbols "0123456789.%-KM/H"
gen font_rcbi_40 40 4 "$T/RobotoCondensed-BoldSlant10.ttf" --symbols "0123456789.%-"
# car_thickgreen 的时间
gen font_ms6_48 48 4 "$T/Montserrat-SemiBold.ttf" --symbols "0123456789:"
# car_warn：S3GateHeiMd 是思源黑体 Normal 加粗 32 单位（tools/fonts/make_embolden_n.py，命令见脚本开头）
gen font_heimd_188 188 4 "$T/S3GateHeiMd.ttf" --symbols "0123456789-"
gen font_shs_40 40 4 "$src/SourceHanSansSC-Normal.otf" --symbols "0123456789:-"
# car_compassclock 的时间
gen font_dj_73 73 4 "$src/DejaVuSans.ttf" --symbols "0123456789-"
# Oxanium-Medium/SemiBold 由 Oxanium[wght].ttf 用 fontTools instancer 切 wght=500/600
gen font_ox5_64 64 4 "$T/Oxanium-Medium.ttf" --symbols "0123456789-"
gen font_ox6_31 31 4 "$T/Oxanium-SemiBold.ttf" --symbols "0123456789-"
gen font_ox5_21 21 4 "$T/Oxanium-Medium.ttf" --symbols "0123456789"
gen font_rcb_14 14 4 "$T/RobotoCondensed-Bold.ttf" --symbols "km/h"
gen font_mxb_170 170 4 "$T/Montserrat-ExtraBold.ttf" --symbols "0123456789-"
# S3GateSansBd：Liberation Sans 加粗 100 单位，顶替 Roboto Bold（tools/fonts/make_embolden_n.py <LiberationSans-Regular.ttf> tools/fonts/S3GateSansBd.ttf 100 S3GateSansBd "0123456789-"）
gen font_sbd_84 84 4 "$T/S3GateSansBd.ttf" --symbols "0123456789-"
# car_rainbow：S3GateWide-800 是 Orbitron[wght] 切 wght=800（按 OFL 保留名改名）
gen font_sw9_116 116 4 "$T/S3GateWide-900.ttf" --symbols "0123456789-"
gen font_sw8_18 18 4 "$T/S3GateWide-800.ttf" --symbols "km/h"
# car_whiteface、car_dense
gen font_nsb_79 79 4 "$T/NotoSansSC-Bold.otf" --symbols "0123456789-"
gen font_shs_39 39 4 "$src/SourceHanSansSC-Normal.otf" --symbols "012345678"
gen font_mb_82 82 4 "$B" --symbols "0123456789-PRND"
gen font_lato_31 31 4 "$LA" --symbols "0123456789"
# car_radialclock、car_infinity、car_limit
gen font_sw_47 47 4 "$T/S3GateWide-500.ttf" --symbols "0123456789"
gen font_rjb_36 36 4 "$T/Rajdhani-Bold.ttf" --symbols "0123456789-:%°Ckm"
gen font_rjb_28 28 4 "$T/Rajdhani-Bold.ttf" --symbols "ABCDEFGHIMNOPRSTUW-"
gen font_smd_198 198 4 "$T/S3GateSansMd.ttf" --symbols "0123456789-"
gen font_smd_88 88 4 "$T/S3GateSansMd.ttf" --symbols "0123456789-"   # cockpit 车速
# car_bluerpm、car_pointer。Oxanium-Regular 由 Oxanium[wght].ttf 切 wght=400
gen font_mb_128 128 4 "$B" --symbols "0123456789-PRND"
# car_park 大号档位（字高约 106）
gen font_mb_152 152 4 "$B" --symbols "0123456789-PRND"
gen font_lato_60d 60 4 "$LA" --symbols "0123456789.km-"
gen font_ox4_31 31 4 "$T/Oxanium-Regular.ttf" --symbols "0123456789:-"
gen font_ox4_34 34 4 "$T/Oxanium-Regular.ttf" --symbols "0123456789:-"
# moto_wire、bike_graph。Lato-Bold.ttf 是本机 App 里带的 Lato 2.015 原文件（OFL，见 OFL-lato.txt）
gen font_latob_60 60 4 "$T/Lato-Bold.ttf" --symbols "0123456789.km-"
gen font_lato_24 24 4 "$LA" --symbols "km"
gen font_bc_48 48 4 "$T/BarlowCondensed-Bold.ttf" --symbols "0123456789.-"
gen font_bc_30d 30 4 "$T/BarlowCondensed-Bold.ttf" --symbols "0123456789.-"
gen font_bc_68 68 4 "$T/BarlowCondensed-Bold.ttf" --symbols "0123456789.-"
# car_sticker 的车速
gen font_sw5_61 61 4 "$T/S3GateWide-500.ttf" --symbols "0123456789-"
# car_sunmoon 的车速和数据卡数字
gen font_mxb_96 96 4 "$T/Montserrat-ExtraBold.ttf" --symbols "0123456789-"
gen font_mxb_40 40 4 "$T/Montserrat-ExtraBold.ttf" --symbols "0123456789-°"
# car_racetrack 的时间、温度、胎压，car_wave 的时间和百分比
gen font_lato_35 35 4 "$LA" --symbols "0123456789:-"
gen font_lato_30 30 4 "$LA" --symbols "0123456789-°C"
gen font_lato_26 26 4 "$LA" --symbols "0123456789.-"
gen font_rjb_40 40 4 "$T/Rajdhani-Bold.ttf" --symbols "0123456789:-"
gen font_rjb_23 23 4 "$T/Rajdhani-Bold.ttf" --symbols "0123456789%-"
# car_spotlight 的档位：S3GateSansMdPRND 是 S3GateSansMd 同参数补的 P R N D -（tools/fonts/make_embolden_n.py <LiberationSans-Regular.ttf> tools/fonts/S3GateSansMdPRND.ttf 36 S3GateSansMd "PRND-"）
gen font_ssm_72 72 4 "$T/S3GateSansMdPRND.ttf" --symbols "PRND-" --font "$T/S3GateSansMd.ttf" --symbols "0123456789"
# car_gtarget 的 G 值
gen font_ox6_36 36 4 "$T/Oxanium-SemiBold.ttf" --symbols "0123456789.-"
# car_pixelsunset：S3GatePixel4x7E 是 4×7 加 - C V .（tools/fonts/make_pixel5x7.py），字号 8k 时每点 k px
gen font_p4_104 104 1 "$T/S3GatePixel4x7E.ttf" --symbols "0123456789-"
gen font_p4_24 24 1 "$T/S3GatePixel4x7E.ttf" --symbols "0123456789-.CVPRND"
# car_skin：RobotoCondensed-BlackSlant6 是 Roboto Condensed Black 右倾 6°（tools/fonts/make_slant_n.py "$T/RobotoCondensed-Black.ttf" tools/fonts/RobotoCondensed-BlackSlant6.ttf 6）
gen font_mb_33 33 4 "$B" --symbols "0123456789-°PRND"
gen font_rcbk_s86 117 4 "$T/RobotoCondensed-BlackSlant6.ttf" --symbols "0123456789-"
gen font_rcbk_s79 107 4 "$T/RobotoCondensed-BlackSlant6.ttf" --symbols "0123456789-"
gen font_cnb_18 18 4 "$T/NotoSansSC-Bold.otf" --symbols "电压异常正-实时"
# car_camo
gen font_mb_155 155 4 "$B" --symbols "0123456789-"
gen font_mb_77 77 4 "$B" --symbols "PRND-0123456789"
# car_spectrum、car_waveclock 的时间。S3GateDjBd 是 DejaVu Sans 加粗 77 单位（tools/fonts/make_embolden_n.py "$src/DejaVuSans.ttf" tools/fonts/S3GateDjBd.ttf 77 S3GateDjBd "0123456789:-"）
gen font_sw_79 78 4 "$T/S3GateWide-500.ttf" --symbols "0123456789:-"
gen font_djb_80 74 4 "$T/S3GateDjBd.ttf" --symbols "0123456789:-"
# bike_segment 的车速、坡度：Jost-SemiBold 由 Jost[wght].ttf 切 wght=600、只留数字（tools/fonts/make_wght_subset.py <Jost[wght].ttf> 600 tools/fonts/Jost-SemiBold.ttf "0123456789.-"，OFL 见 OFL-jost.txt）
gen font_jo6_59 59 4 "$T/Jost-SemiBold.ttf" --symbols "0123456789.-"
# moto_lightmap 的距离：Roboto-Medium.ttf 是本机 R 自带的 Roboto 2.137 原文件（Apache 2.0，见 Apache-2.0-Roboto.txt）
gen font_rm_56 56 4 "$T/Roboto-Medium.ttf" --symbols "0123456789.-"
# car_liquid 配色 1、car_split 配色 2
gen font_sw45_148 148 4 "$T/S3GateWide-450.ttf" --symbols "0123456789-"
gen font_sw_26 26 4 "$T/S3GateWide-500.ttf" --symbols "0123456789:-"
gen font_lato_71 71 4 "$LA" --symbols "0123456789.-"
# moto_gps、moto_fullring、car_gcross 配色 1：Barlow Condensed Medium/SemiBold（OFL，见 OFL-barlowcondensed.txt）
gen font_bcm_137 137 4 "$T/BarlowCondensed-Medium.ttf" --symbols "0123456789-"
gen font_bcm_40 40 4 "$T/BarlowCondensed-Medium.ttf" --symbols "0123456789.-"
gen font_bcs_150 150 4 "$T/BarlowCondensed-SemiBold.ttf" --symbols "0123456789-"
# car_band：JetBrainsMono-MediumItalicSZ 由 JetBrainsMono-Italic[wght].ttf 用 fontTools instancer 切 wght=500，再把「0」映射到斜杠零 zero.zero
gen font_jbi5_117 117 4 "$T/JetBrainsMono-MediumItalicSZ.ttf" --symbols "0123456789-"
# moto_hud（M17）：车速 Orbitron Black 斜切 10°（tools/fonts/Orbitron-BlackSlant10.ttf，fontTools 从 Orbitron[wght] 切 wght=900 再斜切）60；
# G 值、胎压 Oxanium SemiBold 22；小标签 Oxanium SemiBold 12
gen font_orbs_60 60 4 "$T/Orbitron-BlackSlant10.ttf" --symbols "0123456789-"
gen font_oxs_22 22 4 "$T/Oxanium-SemiBold.ttf" --symbols "0123456789-.+GBar°"
gen font_oxs_12 12 4 "$T/Oxanium-SemiBold.ttf" -r 0x20-0x5f
# car_graffiti：Jost-Medium 由 Jost[wght].ttf 用 fontTools instancer 切 wght=500（笔画量出来比 Bold 细）
gen font_jo5_173 173 4 "$T/Jost-Medium.ttf" --symbols "0123456789-"
# car_white：Noto Sans CJK SC Medium（OFL，见 OFL-NotoSansCJK.txt），比 font_cn_14（Normal）粗、比 font_cnb_14（Bold）细
gen font_cnm_14 14 4 "$T/NotoSansCJKsc-Medium.otf" -r 0x20-0x7e --symbols "$cn"
# car_glow 的 km/h：NotoSansSC-Black-sub.ttf 是 Noto Sans SC 可变字体切 wght=900、只留「km/h 」（tools/fonts/make_wght_subset.py，见 OFL-NotoSansSC-Black.txt）
gen font_cnk_16 16 4 "$T/NotoSansSC-Black-sub.ttf" --symbols "km/h "
# car_minimal 的续航
gen font_mm_21 21 4 "$M" --symbols "0123456789-km"
# 摩托 moto_gps、moto_arcs、moto_cells、moto_fullring、moto_history 的小标签（时钟、Back to menu、副标题、GPS 数据名）：Montserrat-SemiBold 粗、圆、字宽偏宽
for s in 11 14 15; do
    gen font_lbl_msb_$s $s 4 "$T/Montserrat-SemiBold.ttf" -r 0x20-0x7e --symbols "°·"
done
echo "字体已生成到 $out，中文字符：$cn"
