#!/usr/bin/env bash
# 单独编译一个表盘并出预览图，给 pi 并行写表盘用：只编这一个文件，互不影响。
# 用法：tools/try_dial.sh <目录>     目录里要有 dial.c；目录名就是 <模式>_<短名>，模式 = moto/bike/car
# 输出：<目录>/out/*.png，<目录>/out/build.log
# 前提：tools/preview.sh 至少完整跑过一次（LVGL、字体、底图的 .o 缓存在 build-preview/，这里只读不写）。
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
dir="$(cd "$1" && pwd)"
base="$(basename "$dir")"
mode="${base%%_*}"
short="${base#*_}"
case "$mode" in moto) idx=0 ;; bike) idx=1 ;; car) idx=2 ;; *) echo "目录名要以 moto_/bike_/car_ 开头" >&2; exit 2 ;; esac
bd="$root/build-preview"
[ -d "$bd/lvgl" ] && [ -d "$bd/assets" ] || { echo "先跑一次 tools/preview.sh" >&2; exit 2; }
lv="$root/managed_components/lvgl__lvgl"
out="$dir/out"
mkdir -p "$out"
rm -f "$out"/*.png

# 只登记这一个表盘的注册表
cat > "$out/registry_one.c" <<EOF
#include "app.h"
#include "uk.h"
extern const dial_t dial_${base};
static const dial_t *const one[] = {&dial_${base}};
const app_t g_apps[] = {
    {"摩托", UK_MOTO, one, $([ $idx = 0 ] && echo 1 || echo 0)},
    {"自行车", UK_BIKE, one, $([ $idx = 1 ] && echo 1 || echo 0)},
    {"汽车", UK_CAR, one, $([ $idx = 2 ] && echo 1 || echo 0)},
};
const int g_app_count = 3;
EOF

cflags=(-O1 -w -DLV_CONF_INCLUDE_SIMPLE -I"$root/tools/preview" -I"$lv" -I"$lv/src" -I"$root/main" -I"$root/main/dials" -I"$root/main/dials/assets" -I"$root/main/dials/assets/thumbs")
# 除了注册表和其他表盘，main/dials 里的共用文件（uk.c、popup.c 等）都要
shared=()
for f in "$root"/main/dials/*.c; do
    case "$(basename "$f")" in moto_*|bike_*|car_*|registry.c) ;; *) shared+=("$f") ;; esac
done
if ! cc "${cflags[@]}" -o "$out/preview" "$root/tools/preview/preview.c" "${shared[@]}" \
        "$root/main/motonav.c" "$root/main/mapfc.c" "$root/main/panel.c" "$root/main/phone_apply.c" "$root/main/s3ext.c" "$root/main/climb_view.c" "$root/main/speed_hist.c" "$root/main/menu.c" "$root/main/autopage.c" "$root/main/ride_model.c" "$root/main/model.c" "$root/main/coach.c" "$root/main/power_est.c" "$root/main/hr.c" "$root/main/music_spec.c" "$root/tools/preview/sys_mock.c" "$out/registry_one.c" "$dir/dial.c" "$bd"/assets/*.o "$bd"/lvgl/*.o -lz -lm > "$out/build.log" 2>&1; then
    # -w 关了警告，这里再用 -Wall 只编 dial.c 给出可读的错误
    cc "${cflags[@]/-w/}" -Wall -fsyntax-only "$dir/dial.c" >> "$out/build.log" 2>&1 || true
    echo "编译失败，见 $out/build.log"
    tail -30 "$out/build.log"
    exit 1
fi
"$out/preview" "$out" "$short" | tail -1
