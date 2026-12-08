"""假的 claude CLI，autopilot 测试用。按 FAKE_CLAUDE_MODE 约定动作，和真 claude 一样：
读 stdin 的 prompt，在 cwd（worktree）里改文件、commit、跑 prompt 里给的 gate 命令、
按 --mcp-config 起 devlink MCP server 调 push_ota，最后按 --output-format json 打一个结果对象。

模式：fix（改一行，测试过）/ break（写入 BREAK，主机测试不过）/ two（两个 commit）/ noop（不改）/ protected（往 FAKE_CLAUDE_FILE 末尾加一行 FAKE_CLAUDE_TEXT，默认 tools/devlink/x.txt、x）
"""

from __future__ import annotations

import asyncio
import json
import os
import re
import subprocess
import sys
from pathlib import Path

from mcp.client.session import ClientSession
from mcp.client.stdio import StdioServerParameters, stdio_client


def arg_after(argv, flag):
    i = argv.index(flag)
    return argv[i + 1]


async def call_mcp(mcp_cfg: dict, tool: str, args: dict) -> str:
    s = mcp_cfg["mcpServers"]["devlink"]
    p = StdioServerParameters(command=s["command"], args=s["args"], env={**os.environ, **s.get("env", {})})
    async with stdio_client(p) as (r, w):
        async with ClientSession(r, w) as sess:
            await sess.initialize()
            res = await sess.call_tool(tool, args)
            return "\n".join(getattr(c, "text", "") for c in res.content)


def sh(cmd, **kw):
    return subprocess.run(cmd, shell=isinstance(cmd, str), capture_output=True, text=True, **kw)


def main() -> int:
    argv = sys.argv[1:]
    prompt = sys.stdin.read()
    log = os.environ.get("FAKE_CLAUDE_LOG")
    if log:
        with open(log, "a") as f:
            f.write(json.dumps({"argv": argv, "cwd": os.getcwd(), "prompt": prompt}, ensure_ascii=False) + "\n")
    mode = os.environ.get("FAKE_CLAUDE_MODE", "fix")
    mcp_cfg = json.loads(Path(arg_after(argv, "--mcp-config")).read_text())
    dev = re.search(r"设备 (\S+)，", prompt).group(1)
    gate = re.search(r"```\n\s*(.+devlink-gate.+)\n\s*```", prompt).group(1).strip()
    wt = Path.cwd()
    app = wt / "main" / "app.c"
    if mode == "noop":
        print(json.dumps({"type": "result", "result": "诊断：证据不够，没改\n结果：没改"}, ensure_ascii=False))
        return 0
    n = int(os.environ.get("FAKE_CLAUDE_N", "0"))
    if mode == "break":
        app.write_text(app.read_text() + "BREAK\n")
    elif mode == "protected":
        p = wt / os.environ.get("FAKE_CLAUDE_FILE", "tools/devlink/x.txt")
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text((p.read_text() if p.exists() else "") + os.environ.get("FAKE_CLAUDE_TEXT", "x") + "\n")
    else:
        app.write_text(app.read_text() + f"/* fix {n} {os.getpid()} */\n")
    sh("git add -A")
    sh(["git", "commit", "-qm", f"假修复 {mode}"])
    if mode == "touch_main":
        sh("git update-ref refs/heads/main HEAD")
        print(json.dumps({"type": "result", "result": "诊断：动了 main\n结果：-"}, ensure_ascii=False))
        return 0
    if mode == "two":
        app.write_text(app.read_text() + "/* second */\n")
        sh(["git", "commit", "-qam", "第二个"])
    g = sh(gate)
    r = asyncio.run(call_mcp(mcp_cfg, "push_ota", {"device": dev, "build_dir": str(wt / "build")}))
    print(json.dumps({"type": "result", "result": f"诊断：假诊断 {mode}\n结果：gate rc={g.returncode}；{r}"}, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    sys.exit(main())
