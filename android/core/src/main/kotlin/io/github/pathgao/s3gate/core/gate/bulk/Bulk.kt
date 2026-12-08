package io.github.pathgao.s3gate.core.gate.bulk

import java.io.ByteArrayOutputStream

/**
 * 'M' 大块数据（MotoNav 协议 2.15）：分片、8 秒没 ACK 整份重发，和 type 2 路线、type 3 图片地图的载荷编码。
 *
 * ```
 * 偏移 长度 字段（小端）
 *  0    1   'M'
 *  1    1   类型 1 矢量地图块 / 2 导航路线 / 3 图片地图 / 4 原路线 / 5 全彩地图帧（S3 扩展，仪表能力位 14）
 *  2    1   编号，每类独立 +1 回绕
 *  3    2   总片数 ≤ 4096（App ≤ 4000）
 *  5    2   片序号
 *  7    4   整份字节数
 * 11    4   本片偏移
 * 15    …   数据
 * ```
 */
object Bulk {
    const val HEADER = 15
    const val MAX_PARTS = 4000
    const val TYPE_ROUTE = 2
    const val TYPE_RASTER = 3
    /** 原路线（G16，导入的高德分享路线画成淡色细线；仪表能力位 19 才发） */
    const val TYPE_GHOST = 4
    /** type 4 点数上限（协议 2.15 表 GHOST_MAX） */
    const val GHOST_PTS = 6000
    /** 固件各类型缓冲上限（协议 2.15 表） */
    val LIMIT = mapOf(1 to 200 * 1024, 2 to 96 * 1024, 3 to 500 * 1024, 4 to 12 + 4 * 6000 + 64, 5 to 192 * 1024)

    /** 分片。MTU 太小（单片数据 < 100，协议 1.4）或超过上限返回 null */
    fun split(type: Int, id: Int, payload: ByteArray, mtu: Int): List<ByteArray>? {
        val per = minOf(mtu - 3, 500) - HEADER
        if (per < 100 || payload.isEmpty() || payload.size > (LIMIT[type] ?: Int.MAX_VALUE)) return null
        val parts = (payload.size + per - 1) / per
        if (parts > MAX_PARTS) return null
        return (0 until parts).map { s ->
            val off = s * per
            val n = minOf(per, payload.size - off)
            val b = ByteArray(HEADER + n)
            b[0] = 'M'.code.toByte(); b[1] = type.toByte(); b[2] = (id and 0xFF).toByte()
            le16(b, 3, parts); le16(b, 5, s); le32(b, 7, payload.size); le32(b, 11, off)
            System.arraycopy(payload, off, b, HEADER, n)
            b
        }
    }

    private fun le16(b: ByteArray, o: Int, v: Int) { b[o] = v.toByte(); b[o + 1] = (v shr 8).toByte() }
    private fun le32(b: ByteArray, o: Int, v: Int) { for (i in 0..3) b[o + i] = (v shr (8 * i)).toByte() }

    private class Out : ByteArrayOutputStream() {
        fun u8(v: Int) = write(v and 0xFF)
        fun u16(v: Int) { write(v and 0xFF); write((v shr 8) and 0xFF) }
        fun i32(v: Int) { for (i in 0..3) write((v shr (8 * i)) and 0xFF) }
    }

    /** 路线上一个红绿灯：平面坐标（米）、所在段号、段内比例 0–255 */
    data class RouteLight(val x: Int, val y: Int, val seg: Int, val frac: Int)

    /**
     * type 2 导航路线载荷：`u16 坐标系, i32 起点x, i32 起点y, u16 点数, (n-1)×{i16 dx, i16 dy}, [u16 红绿灯数, m×{i32 x, i32 y, u16 段, u8 比例}]`。
     * [pts] 是平面坐标（米）。相邻点差超过 ±32767 米的中间插点（协议：「相邻点差超 30 km 插中间点」）
     */
    fun route(frame: Int, pts: List<Pair<Int, Int>>, lights: List<RouteLight> = emptyList()): ByteArray {
        require(pts.isNotEmpty())
        val p = densify(pts)
        require(p.size <= 24000) { "路线点太多：${p.size}" }
        val o = Out()
        o.u16(frame); o.i32(p[0].first); o.i32(p[0].second); o.u16(p.size)
        for (i in 1 until p.size) { o.u16(p[i].first - p[i - 1].first); o.u16(p[i].second - p[i - 1].second) }
        val l = lights.take(600)
        o.u16(l.size)
        l.forEach { o.i32(it.x); o.i32(it.y); o.u16(it.seg); o.u8(it.frac) }
        return o.toByteArray()
    }

    /** type 4 原路线载荷：和 type 2 一样的头和增量点，没有红绿灯段（协议 2.15）。[pts] 平面坐标（米），至少 2 点 */
    fun ghost(frame: Int, pts: List<Pair<Int, Int>>): ByteArray {
        val p = densify(pts)
        require(p.size in 2..GHOST_PTS) { "原路线点数不对：${p.size}" }
        val o = Out()
        o.u16(frame); o.i32(p[0].first); o.i32(p[0].second); o.u16(p.size)
        for (i in 1 until p.size) { o.u16(p[i].first - p[i - 1].first); o.u16(p[i].second - p[i - 1].second) }
        return o.toByteArray()
    }

    private fun densify(pts: List<Pair<Int, Int>>): List<Pair<Int, Int>> {
        val r = ArrayList<Pair<Int, Int>>(pts.size)
        r += pts[0]
        for (i in 1 until pts.size) {
            val (x0, y0) = r.last(); val (x1, y1) = pts[i]
            val k = maxOf(Math.abs(x1 - x0), Math.abs(y1 - y0)) / 30000 + 1
            for (j in 1..k) r += (x0 + (x1 - x0) * j / k) to (y0 + (y1 - y0) * j / k)
        }
        return r
    }

    /**
     * Douglas-Peucker 抽稀（协议：容差 2 米起，超过点数上限逐步放宽）。平面坐标米
     */
    fun simplify(pts: List<Pair<Int, Int>>, maxPts: Int = 24000): List<Pair<Int, Int>> {
        var tol = 2.0
        var r = dp(pts, tol)
        while (r.size > maxPts) { tol *= 1.5; r = dp(pts, tol) }
        return r
    }

    private fun dp(p: List<Pair<Int, Int>>, tol: Double): List<Pair<Int, Int>> {
        if (p.size < 3) return p
        val keep = BooleanArray(p.size); keep[0] = true; keep[p.size - 1] = true
        val stack = ArrayDeque<Pair<Int, Int>>(); stack.addLast(0 to p.size - 1)
        while (stack.isNotEmpty()) {
            val (a, b) = stack.removeLast()
            var best = -1; var bd = tol
            val ax = p[a].first.toDouble(); val ay = p[a].second.toDouble()
            val dx = p[b].first - ax; val dy = p[b].second - ay
            val len = Math.hypot(dx, dy)
            for (i in a + 1 until b) {
                val d = if (len == 0.0) Math.hypot(p[i].first - ax, p[i].second - ay)
                else Math.abs(dy * (p[i].first - ax) - dx * (p[i].second - ay)) / len
                if (d > bd) { bd = d; best = i }
            }
            if (best >= 0) { keep[best] = true; stack.addLast(a to best); stack.addLast(best to b) }
        }
        return p.filterIndexed { i, _ -> keep[i] }
    }

    /** type 3 的颜色编号（普通图）：0 街区 1 道路 2 绿地 3 水面 */
    object Px { const val BLOCK = 0; const val ROAD = 1; const val GREEN = 2; const val WATER = 3 }

    /**
     * type 3 图片地图载荷：`u16 坐标系, i32 左上x, i32 左上y（米，第 0 行最北）, u16 w, u16 h, u16 flags（低 14 位每像素毫米数）, RLE 像素流`。
     * RLE：字节 b，颜色 = b & 0x0F，r = b >> 4；r < 15 连续 r+1 个，r = 15 再读 1 字节 k，连续 16+k 个（最多 271）。
     * [px] 按行，每个是颜色编号 0–3
     */
    fun raster(frame: Int, x0: Int, y0: Int, w: Int, h: Int, mmPerPx: Int, px: ByteArray): ByteArray {
        require(px.size == w * h && w in 1..1300 && h in 1..1300 && mmPerPx in 1..0x3FFF)
        val o = Out()
        o.u16(frame); o.i32(x0); o.i32(y0); o.u16(w); o.u16(h); o.u16(mmPerPx)
        var i = 0
        while (i < px.size) {
            val c = px[i].toInt() and 0x0F
            var n = 1
            while (i + n < px.size && n < 271 && (px[i + n].toInt() and 0x0F) == c) n++
            if (n <= 15) o.u8(((n - 1) shl 4) or c) else { o.u8((15 shl 4) or c); o.u8(n - 16) }
            i += n
        }
        return o.toByteArray()
    }

    /** 解 RLE（测试和自检用）。像素数不对返回 null（固件同样整份作废） */
    fun unRle(rle: ByteArray, from: Int, count: Int): ByteArray? {
        val out = ByteArray(count); var n = 0; var i = from
        while (i < rle.size && n < count) {
            val b = rle[i++].toInt() and 0xFF
            val r = b shr 4
            val run = if (r < 15) r + 1 else { if (i >= rle.size) return null; 16 + (rle[i++].toInt() and 0xFF) }
            if (n + run > count) return null
            repeat(run) { out[n++] = (b and 0x0F).toByte() }
        }
        return if (n == count) out else null
    }
}

/**
 * 'M' 发送端的确认表（协议 2.15 App 侧）：每类最近一份，8 秒没收到 `K,类型,编号` 整份重发（编号不变，仪表按位图补洞）；
 * 连接就绪时全部重发。纯逻辑，时间由调用方给
 */
class BulkTracker(private val resendMs: Long = 8_000) {
    class Pending(val type: Int, val id: Int, val payload: ByteArray, var sentAt: Long, var acked: Boolean = false)
    private val last = HashMap<Int, Pending>()
    private val ids = HashMap<Int, Int>()

    /** 新的一份：分配编号，记下来。返回编号 */
    fun add(type: Int, payload: ByteArray, now: Long): Int {
        val id = ((ids[type] ?: -1) + 1) and 0xFF
        ids[type] = id
        last[type] = Pending(type, id, payload, now)
        return id
    }

    fun onAck(type: Int, id: Int) { last[type]?.takeIf { it.id == id }?.acked = true }

    /** 到期没确认的，返回并记下重发时间 */
    fun due(now: Long): List<Pending> = last.values.filter { !it.acked && now - it.sentAt >= resendMs }.onEach { it.sentAt = now }

    /** 重连：全部当没确认，马上重发 */
    fun all(now: Long): List<Pending> = last.values.onEach { it.acked = false; it.sentAt = now }.toList()

    /**
     * 仪表回报缺片（`G,MN`，能力位 17）：是这一类型最近一份、还没确认的，按同一 [mtu] 重新切片，挑出缺的那些返回，
     * 并把 8 秒重发的计时从现在算（刚补过，不马上整份重发）。对不上（编号旧了、已确认、片数和现在切的不一样：MTU 变过）返回 null，
     * 留给 8 秒整份重发
     */
    fun repair(type: Int, id: Int, parts: Int, seqs: List<Int>, mtu: Int, now: Long): Pair<Pending, List<ByteArray>>? {
        val p = last[type]?.takeIf { it.id == id && !it.acked } ?: return null
        val chunks = Bulk.split(type, id, p.payload, mtu)?.takeIf { it.size == parts } ?: return null
        val pick = seqs.distinct().mapNotNull { chunks.getOrNull(it) }
        if (pick.isEmpty()) return null
        p.sentAt = now
        return p to pick
    }

    fun isAcked(type: Int) = last[type]?.acked == true
    fun clear(type: Int) { last.remove(type) }
}
