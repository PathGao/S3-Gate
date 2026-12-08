#!/usr/bin/env bash
# devlink 屏上提示用的小字体（24 px，4 bpp）：ASCII + 下面这几个字。改了 dl_ui.c 里的提示文字要加字就改 SYMS 再跑一次。
# 不并进 main/fonts 的 font_cn_24：那份由 tools/gen_cn.sh 按 main/ 里的字符串生成，组件里的字收不进去。
# 用法：LV_FONT_CONV="npx --offline -y lv_font_conv" bash components/devlink/gen_font.sh
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$root"   # 用相对路径，生成的文件头里不留本机路径
conv=${LV_FONT_CONV:-"npx -y lv_font_conv"}
SYMS="●录音秒已标记更新中"
$conv --no-compress --no-prefilter --format lvgl --lv-include lvgl.h --lv-font-name font_dl_24 \
    --size 24 --bpp 4 --font managed_components/lvgl__lvgl/scripts/built_in_font/SourceHanSansSC-Normal.otf \
    -r 0x20-0x7e --symbols "$SYMS" -o components/devlink/font_dl_24.c
