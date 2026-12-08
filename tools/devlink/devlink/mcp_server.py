"""stdio MCP server：读 bridge 写的 SQLite，给 agent 查日志、崩溃、语音，发下行命令，推固件。

返回都是短文本，按行，默认限制行数。时间参数（since/until）接受：
  "-10m" / "-2h" / "-30s"（相对现在）、unix 秒、"HH:MM[:SS]"（今天本地时间）、ISO 时间。
"""

from __future__ import annotations

import argparse
import json
import re
import sqlite3
import sys
import time
from datetime import datetime
from pathlib import Path

from mcp.server.mcpserver import MCPServer

from . import config as cfgmod
from . import proto, store
from .mqttpub import PublishError, publish_down

_cfg: cfgmod.Config | None = None


def cfg() -> cfgmod.Config:
    global _cfg
    if _cfg is None:
        _cfg = cfgmod.load(None)
    return _cfg


def db():
    c = cfg()
    if not c.db.exists():
        raise ValueError(f"库 {c.db} 还不存在：bridge 没跑过？先起 devlink-bridge")
    return store.connect(c.db)


def parse_time(v: str | float | None) -> float | None:
    if v is None or v == "":
        return None
    if isinstance(v, (int, float)):
        return float(v)
    s = str(v).strip()
    m = re.fullmatch(r"-(\d+(?:\.\d+)?)([smhd])", s)
    if m:
        return time.time() - float(m.group(1)) * {"s": 1, "m": 60, "h": 3600, "d": 86400}[m.group(2)]
    if re.fullmatch(r"\d+(\.\d+)?", s):
        return float(s)
    m = re.fullmatch(r"(\d{1,2}):(\d{2})(?::(\d{2}))?", s)
    if m:
        d = datetime.now().replace(hour=int(m.group(1)), minute=int(m.group(2)), second=int(m.group(3) or 0), microsecond=0)
        return d.timestamp()
    try:
        return datetime.fromisoformat(s).timestamp()
    except ValueError:
        raise ValueError(f"看不懂的时间 {s!r}：用 -10m、unix 秒、HH:MM 或 ISO")


def hms(ts: float | None) -> str:
    if ts is None:
        return "-"
    lt = time.localtime(ts)
    if time.strftime("%Y%m%d", lt) == time.strftime("%Y%m%d"):
        return time.strftime("%H:%M:%S", lt)
    return time.strftime("%m-%d %H:%M:%S", lt)


def ago(ts: float | None) -> str:
    if ts is None:
        return "从未"
    d = time.time() - ts
    if d < 90:
        return f"{d:.0f} 秒前"
    if d < 5400:
        return f"{d / 60:.0f} 分钟前"
    return f"{d / 3600:.1f} 小时前"


def pick_dev(conn, device: str | None) -> str:
    devs = store.known_devices(conn)
    if device:
        return device
    if len(devs) == 1:
        return devs[0]
    if not devs:
        raise ValueError("库里还没有任何设备")
    raise ValueError(f"有多台设备，指定 device：{', '.join(devs)}")


def _time_where(since, until, col="rx_ts") -> tuple[str, list]:
    w, a = [], []
    s, u = parse_time(since), parse_time(until)
    if s is not None:
        w.append(f"{col} >= ?")
        a.append(s)
    if u is not None:
        w.append(f"{col} <= ?")
        a.append(u)
    return (" AND " + " AND ".join(w)) if w else "", a


mcp = MCPServer(
    "s3g-devlink",
    instructions="S3-Gate 圆屏现场调试回传。先 status，再按需 logs/marks/coredumps。push_ota 前必须先跑 devlink-gate。",
)


@mcp.tool()
def status(device: str | None = None) -> str:
    """设备在线、App 在线、最近指标、固件版本、丢帧、最近 OTA。"""
    conn = db()
    dev = pick_dev(conn, device)
    out = []
    d = conn.execute("SELECT * FROM devices WHERE dev=?", (dev,)).fetchone()
    win = cfg().online_window_s
    if d:
        on = d["last_rx"] and time.time() - d["last_rx"] < win
        out.append(f"设备 {dev}：{'在线' if on else '离线'}（最后收到 {ago(d['last_rx'])}，第 {d['boot']} 次开机记录）")
    else:
        out.append(f"设备 {dev}：没收到过上行帧")
    a = conn.execute("SELECT * FROM app_state WHERE dev=? ORDER BY id DESC LIMIT 1", (dev,)).fetchone()
    if a:
        out.append(f"App：{'在线' if a['online'] else '离线'}，BLE {'连着' if a['ble'] else '没连'}（{ago(a['rx_ts'])}）")
    else:
        out.append("App：没收到过 app 主题")
    m = conn.execute("SELECT * FROM metrics WHERE dev=? ORDER BY id DESC LIMIT 1", (dev,)).fetchone()
    if m:
        j = json.loads(m["json"])
        keys = ["up", "heap", "heap_min", "psram", "cpu", "spd", "mode", "phone", "rssi"]
        out.append("指标（" + ago(m["rx_ts"]) + "）：" + " ".join(f"{k}={j[k]}" for k in keys if k in j))
        fw = j.get("fw")
    else:
        fw = None
    b = conn.execute("SELECT json, rx_ts FROM events WHERE dev=? AND ev='boot' ORDER BY id DESC LIMIT 1", (dev,)).fetchone()
    if b:
        bj = json.loads(b[0])
        fw = fw or bj.get("fw")
        out.append(f"最近开机 {hms(b[1])}：reset={bj.get('reset')} ota_state={bj.get('ota_state')}")
    if fw:
        from .coredump import fw_match

        e = next((r for r in conn.execute("SELECT sha16, src FROM elfs ORDER BY reg_ts DESC") if fw_match(fw, r[0])), None)
        out.append(f"固件 fw={fw}（{'ELF 已登记 ' + e[1] if e else 'ELF 未登记，崩溃解析不了'}）")
    g = conn.execute(
        "SELECT kind, COUNT(*), SUM(missing) FROM gaps WHERE dev=? AND rx_ts > ? GROUP BY kind", (dev, time.time() - 3600)
    ).fetchall()
    if g:
        out.append("近 1 小时丢失：" + "，".join(f"{k} {n} 次共 {s or 0}" for k, n, s in g))
    o = conn.execute("SELECT * FROM ota_sessions WHERE dev=? ORDER BY sid DESC LIMIT 1", (dev,)).fetchone()
    if o:
        out.append(f"最近 OTA sid={o['sid']}：{o['last_state']}（{ago(o['last_ts'])}），fw {o['fw']}")
    h = conn.execute("SELECT v FROM ap_state WHERE k='halted'").fetchone()
    if h and h[0]:
        out.append(f"autopilot 已熔断：{h[0]}")
    return "\n".join(out)


@mcp.tool()
def logs(
    device: str | None = None,
    since: str | None = None,
    until: str | None = None,
    mark: int | None = None,
    around_s: int = 30,
    grep: str | None = None,
    limit: int = 80,
) -> str:
    """查圆屏日志。mark=标记号时取那个标记前后 around_s 秒（按圆屏开机毫秒对齐）；grep 是不分大小写的子串或正则；
    limit 最多返回行数（取最新的）。每行：Mac 收到时间 | 开机毫秒 | 日志。"""
    conn = db()
    dev = pick_dev(conn, device)
    limit = max(1, min(int(limit), 500))
    where, args = "dev=?", [dev]
    head = ""
    if mark is not None:
        mk = conn.execute("SELECT * FROM marks WHERE dev=? AND mark_id=? ORDER BY id DESC LIMIT 1", (dev, mark)).fetchone()
        if not mk:
            return f"没有标记 {mark}"
        if mk["t_ms"] is not None:
            where += " AND boot=? AND ms BETWEEN ? AND ?"
            args += [mk["boot"], mk["t_ms"] - around_s * 1000, mk["t_ms"] + around_s * 1000]
            head = f"标记 {mark}（开机 {mk['t_ms']} ms）前后 {around_s} 秒"
        else:
            where += " AND rx_ts BETWEEN ? AND ?"
            args += [mk["rx_ts"] - around_s, mk["rx_ts"] + around_s]
            head = f"标记 {mark} 没有开机毫秒，按收到时间前后 {around_s} 秒"
    else:
        tw, ta = _time_where(since, until)
        where += tw
        args += ta
    rows = conn.execute(f"SELECT rx_ts, ms, line FROM logs WHERE {where} ORDER BY boot, COALESCE(ms, 0), line_no", args).fetchall()
    if grep:
        try:
            rx = re.compile(grep, re.I)
        except re.error:
            rx = re.compile(re.escape(grep), re.I)
        rows = [r for r in rows if rx.search(r["line"])]
    total = len(rows)
    rows = rows[-limit:]
    lines = [f"{hms(r['rx_ts'])} | {r['ms'] if r['ms'] is not None else '-'} | {r['line'][:300]}" for r in rows]
    meta = f"{head + '，' if head else ''}共 {total} 行" + (f"，只显示最后 {limit} 行" if total > limit else "")
    return meta + ("\n" + "\n".join(lines) if lines else "")


@mcp.tool()
def metrics(device: str | None = None, since: str | None = "-10m", until: str | None = None, keys: str | None = None) -> str:
    """指标汇总：每个键的 最小/平均/最大/最新，外加最多 6 个均匀抽样点。keys 用逗号分隔，默认全部数值键。"""
    conn = db()
    dev = pick_dev(conn, device)
    tw, ta = _time_where(since, until)
    rows = conn.execute(f"SELECT rx_ts, json FROM metrics WHERE dev=?{tw} ORDER BY id", [dev, *ta]).fetchall()
    if not rows:
        return "这段时间没有指标"
    data = [(r[0], json.loads(r[1])) for r in rows]
    want = [k.strip() for k in keys.split(",")] if keys else None
    numeric: dict[str, list[float]] = {}
    for _, j in data:
        for k, v in j.items():
            if k == "t" or (want and k not in want):
                continue
            if isinstance(v, (int, float)) and not isinstance(v, bool):
                numeric.setdefault(k, []).append(v)
    out = [f"{len(data)} 条，{hms(data[0][0])} 到 {hms(data[-1][0])}"]
    for k, vs in numeric.items():
        out.append(f"{k}: min {min(vs):g} avg {sum(vs) / len(vs):.4g} max {max(vs):g} 最新 {vs[-1]:g}")
    step = max(1, len(data) // 6)
    for ts, j in data[::step][:6]:
        out.append(f"  {hms(ts)} " + " ".join(f"{k}={j[k]}" for k in (want or j.keys()) if k in j and k != "t"))
    return "\n".join(out)


@mcp.tool()
def events(device: str | None = None, since: str | None = None, until: str | None = None, ev: str | None = None, limit: int = 30) -> str:
    """事件（boot/mark/voice/ota/ack/reject/coredump/valid/auto_mark/_rollback），最新的在下面。ev 可按名字过滤。"""
    conn = db()
    dev = pick_dev(conn, device)
    tw, ta = _time_where(since, until)
    q = f"SELECT rx_ts, json FROM events WHERE dev=?{tw}"
    a = [dev, *ta]
    if ev:
        q += " AND ev=?"
        a.append(ev)
    rows = conn.execute(q + " ORDER BY id DESC LIMIT ?", [*a, max(1, min(int(limit), 200))]).fetchall()
    if not rows:
        return "没有事件"
    return "\n".join(f"{hms(r[0])} {r[1][:200]}" for r in reversed(rows))


@mcp.tool()
def marks(device: str | None = None, limit: int = 10, mark: int | None = None) -> str:
    """标记列表（含语音转写）。语音转写就是骑手的口头描述。"""
    conn = db()
    dev = pick_dev(conn, device)
    q, a = "SELECT * FROM marks WHERE dev=?", [dev]
    if mark is not None:
        q += " AND mark_id=?"
        a.append(mark)
    rows = conn.execute(q + " ORDER BY id DESC LIMIT ?", [*a, max(1, min(int(limit), 100))]).fetchall()
    if not rows:
        return "没有标记"
    out = []
    for r in reversed(rows):
        s = f"标记 {r['mark_id']} {hms(r['rx_ts'])} 开机 {r['t_ms'] if r['t_ms'] is not None else '-'} ms"
        if r["voice_ms"] or r["wav_path"]:
            s += f" 语音 {(r['voice_ms'] or 0) / 1000:.1f}s"
            if r["audio_missing"]:
                s += f"（缺 {r['audio_missing']} 字节）"
            st = r["transcript_status"]
            s += f"：{r['transcript']}" if st == "done" else f" [转写 {st}]"
        out.append(s)
    return "\n".join(out)


@mcp.tool()
def snaps(device: str | None = None, limit: int = 10, id: int | None = None) -> str:
    """截屏（自动标记时和 snap 命令各一张，233×233 PNG，画屏任务卡死也截得到）。给出 PNG 路径，用 Read 看图。
    id = 截图编号；自动标记的截图编号就是 auto_mark 事件里的 id。"""
    conn = db()
    dev = pick_dev(conn, device)
    q, a = "SELECT * FROM snaps WHERE dev=?", [dev]
    if id is not None:
        q += " AND snap_id=?"
        a.append(id)
    try:
        rows = conn.execute(q + " ORDER BY id DESC LIMIT ?", [*a, max(1, min(int(limit), 100))]).fetchall()
    except sqlite3.OperationalError:
        return "没有截图（库里还没有 snaps 表：bridge 升级后重启一次）"
    if not rows:
        return "没有截图"
    out = []
    for r in reversed(rows):
        s = f"截图 {r['snap_id']} {hms(r['rx_ts'])} {r['w']}×{r['h']} {r['path']}"
        if r["missing"]:
            s += f"（缺 {r['missing']}/{r['bytes']} 字节，图不全）"
        out.append(s)
    return "\n".join(out)


@mcp.tool()
def coredumps(device: str | None = None, limit: int = 5, id: int | None = None, reparse: bool = False) -> str:
    """崩溃转储。不带 id 列最近几条摘要；带 id 给那条的调用栈（最多 60 行）；reparse=True 先用已登记的 ELF 重新解析。"""
    conn = db()
    if id is not None:
        if reparse:
            from .bridge import process_core

            store.connect(cfg().db)  # 确保可写
            process_core(cfg(), conn, id, quiet=True)
        r = conn.execute("SELECT * FROM coredumps WHERE id=?", (id,)).fetchone()
        if not r:
            return f"没有转储 {id}"
        head = f"转储 {id} {hms(r['rx_ts'])} dev={r['dev']} fw={r['fw']} {r['bytes']} 字节 状态={r['status']} sig={r['sig']}\n{r['summary']}"
        det = (r["detail"] or "").splitlines()
        keep = [ln for ln in det if ln.strip()][:60]
        return head + ("\n" + "\n".join(keep) if keep else "") + f"\n文件：{r['path']}"
    dev = pick_dev(conn, device)
    rows = conn.execute("SELECT * FROM coredumps WHERE dev=? ORDER BY id DESC LIMIT ?", (dev, max(1, min(int(limit), 50)))).fetchall()
    if not rows:
        return "没有崩溃转储"
    return "\n".join(
        f"#{r['id']} {hms(r['rx_ts'])} fw={r['fw']} {r['status']} {'已确认' if r['acked'] else '未确认'}：{(r['summary'] or '')[:160]}"
        for r in reversed(rows)
    )


@mcp.tool()
def send(op: str, device: str | None = None, args: dict | None = None, wait_s: float = 8) -> str:
    """发下行命令（docs/devlink.md 第 2 节）：mark / logs{level,tag} / reboot / wifi{ssid,pass} / ota_cancel / cd_ack。
    e2e_ack 不发（只由 bridge 自动回）。
    推固件只能用 push_ota，这里不发 ota。发完等最多 wait_s 秒看圆屏回的 ack/reject（需要 bridge 在跑）。"""
    if op == "ota":
        return "send 不发 ota：推固件用 push_ota（要过 gate、限速和签名）"
    if op == "e2e_ack":
        return "send 不发 e2e_ack：它只由 bridge 收到圆屏的 e2e 请求时自动回，证明回路是通的"
    if op not in proto.SEND_OPS:
        return f"不认识的 op {op!r}，可用：{', '.join(sorted(proto.SEND_OPS))}"
    args = dict(args or {})
    if "op" in args and args["op"] != op:
        return f"args 里的 op={args['op']!r} 和 op={op!r} 不一致，没发"
    cmd = {**args, "op": op}  # 先合并再校验：最终发出去的 op 就是上面放行的那个
    if cmd["op"] not in proto.SEND_OPS:
        return f"不认识的 op {cmd['op']!r}"
    conn = db()
    dev = pick_dev(conn, device)
    t0 = time.time()
    try:
        payload = publish_down(cfg(), dev, cmd)
    except PublishError as e:
        return f"没发出去：{e}"
    w = store.connect(cfg().db)
    w.execute("INSERT INTO sent(dev, ts, op, json) VALUES(?,?,?,?)", (dev, t0, op, payload))
    w.commit()
    deadline = t0 + max(0.0, min(float(wait_s), 60))
    while True:
        r = conn.execute(
            "SELECT ev, json FROM events WHERE dev=? AND rx_ts >= ? AND ev IN ('ack','reject') ORDER BY id", (dev, t0 - 0.5)
        ).fetchall()
        for ev, j in r:
            if json.loads(j).get("op") == op:
                return f"已发 {payload}，圆屏回 {ev}：{j}"
        if time.time() >= deadline:
            return f"已发 {payload}，{wait_s:g} 秒内没收到 ack（App 或圆屏可能不在线，消息在 broker 上排队）"
        time.sleep(0.3)


@mcp.tool()
def push_ota(device: str | None = None, build_dir: str | None = None, dry_run: bool = False) -> str:
    """推固件：检查 gate 记录和护栏 → 上传 bin（文件名 sha256）→ 登记 ELF → 发 ota 命令。
    build_dir 默认配置里的 [ota] build_dir。dry_run=True 只检查和显示命令，不上传不发送。"""
    from .ota import Refused, push_ota as _push

    conn = db()
    dev = pick_dev(conn, device)
    try:
        return _push(cfg(), dev, Path(build_dir) if build_dir else None, dry_run)
    except Refused as e:
        return f"拒绝推送：{e}"
    except (FileNotFoundError, RuntimeError, PublishError) as e:
        return f"推送失败：{e}"


def main(argv=None) -> int:
    global _cfg
    ap = argparse.ArgumentParser(description="S3-Gate devlink MCP server（stdio）")
    ap.add_argument("--config")
    a = ap.parse_args(argv)
    try:
        _cfg = cfgmod.load(a.config)
    except cfgmod.ConfigError as e:
        print(f"配置错误：{e}", file=sys.stderr)
        return 2
    mcp.run()
    return 0


if __name__ == "__main__":
    sys.exit(main())
