"""devlink-call：在命令行里经 MCP（stdio）调一个工具，等于 agent 调一次。测试和手动排查用。

  devlink-call status
  devlink-call logs '{"mark": 3, "around_s": 20}'
  devlink-call push_ota '{"dry_run": true}'
"""

from __future__ import annotations

import argparse
import asyncio
import json
import os
import sys

from mcp.client.session import ClientSession
from mcp.client.stdio import StdioServerParameters, stdio_client


async def call_tools(calls: list[tuple[str, dict]], config: str | None = None, env: dict | None = None) -> list[tuple[bool, str]]:
    """一次起 server，按顺序调多个工具。返回 [(是否出错, 文本)]。"""
    args = ["-m", "devlink.mcp_server"] + (["--config", config] if config else [])
    params = StdioServerParameters(command=sys.executable, args=args, env={**os.environ, **(env or {})})
    out = []
    async with stdio_client(params) as (r, w):
        async with ClientSession(r, w) as s:
            await s.initialize()
            for name, a in calls:
                res = await s.call_tool(name, a)
                text = "\n".join(getattr(c, "text", "") for c in res.content)
                out.append((bool(res.is_error), text))
    return out


async def list_tools(config: str | None = None) -> list[str]:
    args = ["-m", "devlink.mcp_server"] + (["--config", config] if config else [])
    params = StdioServerParameters(command=sys.executable, args=args, env=dict(os.environ))
    async with stdio_client(params) as (r, w):
        async with ClientSession(r, w) as s:
            await s.initialize()
            t = await s.list_tools()
            return [x.name for x in t.tools]


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="经 MCP 调 devlink 的一个工具")
    ap.add_argument("--config")
    ap.add_argument("tool")
    ap.add_argument("args", nargs="?", default="{}", help="JSON 对象")
    a = ap.parse_args(argv)
    [(err, text)] = asyncio.run(call_tools([(a.tool, json.loads(a.args))], a.config))
    print(text)
    return 1 if err or text.startswith(("拒绝推送", "推送失败")) else 0


if __name__ == "__main__":
    sys.exit(main())
