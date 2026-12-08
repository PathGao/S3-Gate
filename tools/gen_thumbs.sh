#!/usr/bin/env bash
# 表盘选择页的预览图（docs/operation-logic.md 3.2）：编进固件的小 JPEG。
# 流程：preview --export（和 tools/export_dials.sh 同一套渲染，466 px，圆外涂黑）
#       → sips 缩到 200 px、转 JPEG → 写成 C 数组 main/dials/assets/thumbs/thumbs.c。
# 只收主表盘（侧页不进选择页），每套配色一张。表盘或配色改了要重跑。
# 用法：tools/gen_thumbs.sh [JPEG 质量，默认 80]
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
q="${1:-80}"
out="$root/main/dials/assets/thumbs"
bd="${PREVIEW_BUILD_DIR:-$root/build-preview}"
tmp="$(mktemp -d "${TMPDIR:-/tmp}/thumbs.XXXX")"
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$out"
# preview 程序链接了选择页，选择页要 thumbs.c：第一次没有时先放一个空表
if [ ! -f "$out/thumbs.c" ]; then
    printf '#include "thumbs.h"\nconst thumb_t g_thumbs[1];\nconst int g_thumb_count = 0;\n' > "$out/thumbs.c"
fi
"$root/tools/preview.sh" "$tmp/none" "__none__" >/dev/null
"$bd/preview" --export "$tmp" >/dev/null
for f in "$tmp"/*_p*.png; do
    sips -Z 200 -s format jpeg -s formatOptions "$q" "$f" --out "${f%.png}.jpg" >/dev/null
done
python3 - "$tmp" "$out/thumbs.c" "$q" <<'PY'
import json, os, sys
tmp, dst, q = sys.argv[1], sys.argv[2], sys.argv[3]
dials = json.load(open(os.path.join(tmp, "dials.json")))["dials"]
rows, arrays, total = [], [], 0
for d in dials:
    if d["side"]:
        continue
    for p in range(d["palettes"]):
        data = open(os.path.join(tmp, "%d_%d_p%d.jpg" % (d["mode"], d["index"], p)), "rb").read()
        name = "t_%d_%d_%d" % (d["mode"], d["index"], p)
        hexs = ",".join("0x%02x" % b for b in data)
        lines = [hexs[i:i + 120] for i in range(0, len(hexs), 120)]
        arrays.append("// %s 配色 %d\nstatic const uint8_t %s[%d] = {\n%s\n};\n" % (d["name"], p, name, len(data), "\n".join(lines)))
        rows.append("    {%d, %d, %d, %d, %s}," % (d["mode"], d["index"], p, len(data), name))
        total += len(data)
with open(dst, "w") as f:
    f.write("// 由 tools/gen_thumbs.sh 生成，别手改。%d 张，JPEG 质量 %s，共 %d 字节。\n" % (len(rows), q, total))
    f.write('#include "thumbs.h"\n\n')
    f.write("\n".join(arrays))
    f.write("\nconst thumb_t g_thumbs[] = {\n%s\n};\nconst int g_thumb_count = %d;\n" % ("\n".join(rows), len(rows)))
print("%d thumbs, %d bytes (avg %d) -> %s" % (len(rows), total, total // max(1, len(rows)), dst))
PY
