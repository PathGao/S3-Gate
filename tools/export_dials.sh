#!/usr/bin/env bash
# 给手机 App 打包表盘：dials.json（模式、序号、名字、配色数、是不是侧页，加上 tools/dial_codes.json 的编号 code、
# 中文描述 desc、系列内顺序 order、类 group、Beta 标记 beta / beta_why）和每个表盘每套配色的预览图。
# 用法：tools/export_dials.sh [输出目录]   默认 android/app/src/main/assets/dials
# 预览图是 tools/preview.sh 同一套渲染（466×466），这里缩成 240×240 的 PNG，文件名 <模式>_<序号>_p<配色>.png。
# 先跑一次 tools/preview.sh：它负责编 LVGL、字体和 preview 程序，这里只调 build-preview/preview --export。
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
out="${1:-$root/android/app/src/main/assets/dials}"
bd="${PREVIEW_BUILD_DIR:-$root/build-preview}"
tmp="$(mktemp -d "${TMPDIR:-/tmp}/export_dials.XXXX")"
trap 'rm -rf "$tmp"' EXIT
# 编 preview（只渲染一个不存在的名字，等于只编不出图）
"$root/tools/preview.sh" "$tmp/none" "__none__" >/dev/null
"$bd/preview" --export "$tmp"
mkdir -p "$out"
rm -f "$out"/*.png "$out"/dials.json
for f in "$tmp"/*.png; do
    sips -Z 240 "$f" --out "$out/$(basename "$f")" >/dev/null
done
# 按 (模式, 固件序号) 并入编号表；对不上的表盘直接报错，免得 App 里出现没编号的表盘
python3 - "$tmp/dials.json" "$root/tools/dial_codes.json" "$out/dials.json" <<'PY'
import json, sys
dials = json.load(open(sys.argv[1]))
codes = {(c["mode"], c["fw_index"]): c for c in json.load(open(sys.argv[2]))["dials"]}
for d in dials["dials"]:
    c = codes.get((d["mode"], d["index"]))
    if c is None:
        sys.exit(f"dial_codes.json 里没有模式 {d['mode']} 序号 {d['index']}（{d['name']}）")
    d.update(code=c["code"], desc=c["desc"], order=c["order"], group=c["group"])
    if c.get("beta"):     # 还缺数据（beta_why）：仪表默认不显示，App 表盘管理里归 Beta 分组
        d.update(beta=True, beta_why=c["beta_why"])
    if c.get("hidden"):   # 并进别的表盘、不单独给人选（固件 DIAL_HIDDEN，side 已经是 true，App 列表不出）
        d["hidden"] = True
with open(sys.argv[3], "w") as f:
    f.write('{\n  "version": 1,\n  "dials": [\n')
    f.write(",\n".join("    " + json.dumps(d, ensure_ascii=False) for d in dials["dials"]))
    f.write("\n  ]\n}\n")
PY
echo "$(ls "$out"/*.png | wc -l | tr -d ' ') png + dials.json -> $out"
