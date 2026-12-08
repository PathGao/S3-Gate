#!/usr/bin/env bash
# 表盘或系统界面加了新汉字后，只重新生成中文字体：先生成到临时目录，编过再搬进 main/fonts/，
# 同时更新 build-preview/assets/ 里的 .o 缓存（tools/try_dial.sh 只读这份缓存）。
# 用法：LV_FONT_CONV="npx --offline -y lv_font_conv" bash tools/regen_cn.sh
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root"
lv=managed_components/lvgl__lvgl
bd="${PREVIEW_BUILD_DIR:-$root/build-preview}"
tmp="$(mktemp -d "${TMPDIR:-/tmp}/cnregen.XXXX")"
trap 'rm -rf "$tmp"' EXIT
bash tools/gen_cn.sh "$tmp" >/dev/null
for f in "$tmp"/*.c; do
    cc -O1 -w -DLV_CONF_INCLUDE_SIMPLE -Itools/preview -I$lv -I$lv/src -Imain -Imain/dials -Imain/dials/assets -c "$f" -o "${f%.c}.o"
done
mkdir -p "$bd/assets"
mv "$tmp"/*.o "$bd/assets/"
mv "$tmp"/*.c main/fonts/
echo "regen ok: $(ls main/fonts | wc -l | tr -d ' ') 个字体文件在 main/fonts/"
