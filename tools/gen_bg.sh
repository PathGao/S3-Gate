#!/usr/bin/env bash
# 生成表盘底图：编译 tools/gen_bg/gen_bg.c 并运行，输出 main/dials/assets/bg_*.c（RGB565 C 数组）。
# 用法：tools/gen_bg.sh [PNG 预览目录]
# 改了底图或 main/dials/assets/geom.h 后重跑一次。每张 466×466 底图约 434 KB flash。
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
png="${1:-$root/build-preview/bg}"
bin="$root/build-preview/gen_bg"
mkdir -p "$root/build-preview" "$png"
cc -O2 -I"$root/main/dials/assets" -o "$bin" "$root/tools/gen_bg/gen_bg.c" -lz -lm
"$bin" "$root/main/dials/assets" "$png"
