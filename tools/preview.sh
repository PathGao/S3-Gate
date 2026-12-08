#!/usr/bin/env bash
# 在 macOS 本机编译 LVGL + 全部表盘，按几组典型数据把每个表盘渲染成 PNG。
# 用法：tools/preview.sh [输出目录] [只渲染名字含这个串的表盘]
#       tools/preview.sh --replay <协议日志> <表盘名或 模式序号/表盘名> [输出.png]
#         把 App 导出的协议日志（「关于与诊断 → 协议日志 → 导出」）里手机发给仪表的每一行喂给
#         motonav_parse_text 和 s3ext，再按日志最后一条的时刻渲染这个表盘（docs/phone-app-design.md 第 7 节）。
#         仪表发给手机的 G,LR 当作仪表自己测到的传感器状态，骑行模型每秒跑一次（约定见 preview.c 的 --replay 注释）。
# LVGL 用 managed_components 里同一份源码，编好的 .o 缓存在 build-preview/，第二次只编表盘。
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
replay=""
if [ "${1:-}" = "--replay" ]; then
    [ $# -ge 3 ] || { echo "用法：$0 --replay <协议日志> <表盘名> [输出.png]" >&2; exit 2; }
    replay="$2"; rdial="$3"; rpng="${4:-$(pwd)/replay_${3//\//_}.png}"
    set --
fi
out="${1:-$root/build-preview/dials}"
only="${2:-}"
lv="$root/managed_components/lvgl__lvgl"
bd="${PREVIEW_BUILD_DIR:-$root/build-preview}"
mkdir -p "$bd/lvgl"
cflags=(-O1 -w -DLV_CONF_INCLUDE_SIMPLE -I"$root/tools/preview" -I"$lv" -I"$lv/src" -I"$root/main" -I"$root/main/dials" -I"$root/main/dials/assets" -I"$root/main/dials/assets/thumbs")

# LVGL：每个源文件编一次，并行
find "$lv/src" -name '*.c' | while read -r f; do
    o="$bd/lvgl/$(echo "${f#$lv/src/}" | tr / _).o"
    [ "$o" -nt "$f" ] && [ "$o" -nt "$root/tools/preview/lv_conf.h" ] || echo "$f $o"
done | xargs -P 8 -n 2 sh -c 'cc '"${cflags[*]}"' -c "$0" -o "$1"'

# 底图和字体很大但不常变，单独编成 .o 缓存
mkdir -p "$bd/assets"
for f in "$root"/main/dials/assets/*.c "$root"/main/dials/assets/thumbs/*.c "$root"/main/fonts/*.c; do
    o="$bd/assets/$(basename "$f" .c).o"
    [ "$o" -nt "$f" ] || cc "${cflags[@]}" -c "$f" -o "$o"
done
cc "${cflags[@]}" -o "$bd/preview" "$root/tools/preview/preview.c" "$root"/main/dials/*.c "$root/main/motonav.c" "$root/main/mapfc.c" \
    "$root/main/panel.c" "$root/main/phone_apply.c" "$root/main/s3ext.c" "$root/main/climb_view.c" "$root/main/speed_hist.c" "$root/main/menu.c" "$root/main/autopage.c" \
    "$root/main/ride_model.c" "$root/main/model.c" "$root/main/coach.c" "$root/main/power_est.c" "$root/main/hr.c" \
    "$root/main/music_spec.c" "$root/tools/preview/sys_mock.c" \
    "$bd"/assets/*.o "$bd"/lvgl/*.o -lz -lm
if [ -n "$replay" ]; then
    exec "$bd/preview" --replay "$replay" "$rdial" "$rpng"
fi
mkdir -p "$out"
rm -f "$out"/*.png
"$bd/preview" "$out" "${only:-}"
