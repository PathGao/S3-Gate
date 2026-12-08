#!/usr/bin/env bash
# 调 ESP-IDF 5.5.2 的 idf.py。换工具链时只改这里。
# 环境里已经有 IDF_PATH（例如先 source 过自己装的 esp-idf/export.sh）就直接用它；
# 否则用 RD_IDF_HOME（默认 ../DivelinkOS/.cache）下的 esp-idf 和 idf-tools。
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
if [ -z "${IDF_PATH:-}" ]; then
    idf_home="$(cd "${RD_IDF_HOME:-$root/../DivelinkOS/.cache}" && pwd)"
    export IDF_PATH="$idf_home/esp-idf"
    export IDF_TOOLS_PATH="$idf_home/idf-tools"
fi
export IDF_COMPONENT_CACHE_PATH="$root/.cache/components"
source "$IDF_PATH/export.sh" >/dev/null
cd "$root"
exec idf.py "$@"
