#!/usr/bin/env bash
# 主机测试全集：读仓库 README「电脑上跑算法测试」下面那个代码块，里面所有 `cc -I ` 开头的命令逐条跑，
# 任何一条失败就退出非零。同一代码块里的变量行（如 `J=...`）先执行，后面的命令能用到。
# 测试清单只在 README 里维护一份。在仓库根目录下运行（devlink-gate 会这么调）。
# HOST_TESTS_LIST=1：只打印选中的变量行和命令，不跑。
set -uo pipefail
block="$(awk '/电脑上跑算法测试/ { f = 1; next }
              f && /^```/ { if (b) exit; b = 1; next }
              f && b' README.md 2>/dev/null)"
cmds="$(grep -E '^cc -I ' <<< "$block" || true)"
vars="$(grep -E '^[A-Za-z_][A-Za-z0-9_]*=' <<< "$block" || true)"
if [ -z "$cmds" ]; then
  echo "README.md「电脑上跑算法测试」代码块里没找到 'cc -I ...' 测试命令" >&2
  exit 2
fi
if [ "${HOST_TESTS_LIST:-}" = 1 ]; then
  [ -n "$vars" ] && printf '%s\n' "$vars"
  printf '%s\n' "$cmds"
  exit 0
fi
out="$(mktemp -d "${TMPDIR:-/tmp}/s3g-host-tests.XXXXXX")"
trap 'rm -rf "$out"' EXIT
fail=0
n=0
while IFS= read -r line; do
  n=$((n + 1))
  # README 里写的是 /tmp/test_x，换到临时目录，免得和别的会话抢同名文件
  cmd="${line//\/tmp\//$out/}"
  echo "\$ $cmd"
  if ! bash -c "$vars"$'\n'"$cmd"; then
    echo "失败：$line" >&2
    fail=$((fail + 1))
  fi
done <<< "$cmds"
echo "主机测试 $n 组，失败 $fail 组"
[ "$fail" -eq 0 ]
