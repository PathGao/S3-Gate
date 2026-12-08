#!/usr/bin/env bash
# 个人版构建：开 devlink（docs/devlink.md）。和公开版（tools/idf.sh，build/ + sdkconfig）分开放：
# 构建目录 build-devlink/，sdkconfig 也在里面，配置 = sdkconfig.defaults + sdkconfig.devlink。两种构建来回切不用 fullclean。
# 用法同 idf.py：tools/idf-devlink.sh build / flash / monitor
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
exec "$root/tools/idf.sh" -B "$root/build-devlink" -D SDKCONFIG="$root/build-devlink/sdkconfig" \
    -D SDKCONFIG_DEFAULTS="$root/sdkconfig.defaults;$root/sdkconfig.devlink" "$@"
