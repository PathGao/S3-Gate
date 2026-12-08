package io.github.pathgao.s3gate.nav

import android.content.Context
import android.graphics.Bitmap
import android.os.SystemClock
import io.github.pathgao.s3gate.core.geo.Gcj
import io.github.pathgao.s3gate.core.geo.PosFrame
import io.github.pathgao.s3gate.core.map.MapPush
import io.github.pathgao.s3gate.core.nav.LatLon
import java.io.DataInputStream
import java.io.DataOutputStream
import java.io.File
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.roundToInt
import kotlin.math.sin

/**
 * 底图推送（B5，照 OpenRide 的做法）：手机用高德在虚拟屏上现画一张正北朝上的图，裁掉带高德标识的上下两条，按颜色分成街区、道路、绿地、水面四类，
 * 以 'M' type 3 发给仪表（协议 2.15）。坐标：进高德前 WGS→GCJ，载荷里用 WGS 的 `#p` 坐标系。
 * [step] 在主线程等高德画完，调用方别在 GateHub.dispatcher 上 await 太久（PhoneHub 用单独协程）。
 *
 * 什么时候换图（A10）：不再是「离图中心 150 m」，而是按实测「建图 + 传输」耗时 × 车速预测新图到达时车在哪，
 * 那时圆屏视野（[VIEW_M]）会出图就现在换（[MapLead]），新图中心放在到达时车的位置。
 * 有导航路线时沿路线每 [RoutePlan.STEP_M] 预取一张，提前 [RoutePlan.AHEAD_M]，存在手机里（[TileCache]），换图时先找缓存
 */
class MapFeeder(ctx: Context, private val link: LinkRate) {
    private val cacheDir = ctx.cacheDir
    private val vd = VirtualDisplayAmap(ctx, SIZE, SIZE + 2 * LOGO_CUT)
    private val tiles = TileCache(File(ctx.cacheDir, "map_tiles"), CACHE_BYTES)
    private var shots = 0
    /** 仪表上现在这张图的中心（WGS-84）和每像素米数 */
    private var center: LatLon? = null
    private var mpp = 1.03
    private val motion = Motion()
    // 实测：建一张图多久（毫秒）、一张图多大（字节），滑动平均
    private var buildMs = -1.0
    private var bytes = -1.0
    private var plan: RoutePlan? = null
    private var planOf: List<LatLon>? = null
    private var progress = -1.0
    /** 预取失败的节点：这次路线不再试 */
    private val failed = HashSet<Int>()
    var lastError: String? = null; private set
    /** 累计：换图次数、其中用缓存的、预取了几张 */
    var swaps = 0; private set
    var hits = 0; private set
    var prefetched = 0; private set

    /** 一张图从开始建到仪表收齐估计要多久（秒）：建图没测到按 [DEFAULT_BUILD_MS]，大小没测到按 [DEFAULT_BYTES]，链路速度见 [LinkRate] */
    fun leadSec(): Double = ((if (buildMs < 0) DEFAULT_BUILD_MS else buildMs) + link.ms(if (bytes < 0) DEFAULT_BYTES else bytes)) / 1000.0

    private fun limitM() = SIZE / 2.0 * mpp - VIEW_M - SAFETY_M

    /** 该换图了：没图，或者按预测新图到达时视野会出当前这张图 */
    fun due(pos: LatLon): Boolean {
        val c = center ?: return true
        val (dx, dy) = Local.offsetM(c, pos)
        return MapLead.exitDue(dx, dy, motion.heading, motion.speed, leadSec(), limitM())
    }

    /** [due]，或者有路线上的节点还没预取。顺便更新车速、朝向（[now] 毫秒）和路线 */
    fun wants(pos: LatLon, now: Long, route: List<LatLon>?): Boolean {
        motion.update(pos, now)
        if (route !== planOf) {
            planOf = route
            plan = route?.takeIf { it.size >= 2 }?.let { runCatching { RoutePlan(it) }.getOrNull() }
            progress = -1.0; failed.clear()
        }
        plan?.let { progress = it.progress(pos, progress) }
        return due(pos) || nextPrefetch() != null
    }

    private fun nextPrefetch(): Int? {
        val p = plan ?: return null
        return p.targets(progress).firstOrNull { it !in failed && !tiles.has(p.nodes[it]) }
    }

    /**
     * 该换图时出一张 type 3 载荷（先找缓存，没有再现画），返回给调用方发；不该换图时预取一张路线上的图存起来，返回 null。
     * 失败返回 null（[lastError] 写原因）
     */
    suspend fun step(pos: LatLon, frame: PosFrame): ByteArray? {
        lastError = null
        if (due(pos)) {
            // 新图中心：到达时车的位置
            val d = (motion.speed * leadSec()).coerceAtMost(limitM() * 0.8).coerceAtLeast(0.0)
            val aim = Local.ahead(pos, motion.heading, d)
            val lim = limitM()
            val hit = tiles.near(aim, lim).filter { t ->
                val (dx, dy) = Local.offsetM(t.center, pos)
                !MapLead.exitDue(dx, dy, motion.heading, motion.speed, leadSec(), SIZE / 2.0 * t.mpp - VIEW_M - SAFETY_M)
            }.maxByOrNull { t -> val (dx, dy) = Local.offsetM(pos, t.center); dx * sin(motion.heading) + dy * cos(motion.heading) }
            swaps++
            if (hit != null) {
                hits++
                center = hit.center; mpp = hit.mpp
                return hit.forFrame(frame)
            }
            val t = render(aim, frame) ?: return null
            center = t.center; mpp = t.mpp
            return t.payload
        }
        val p = plan ?: return null
        val k = nextPrefetch() ?: return null
        if (render(p.nodes[k], frame) == null) { failed += k; return null }
        prefetched++
        return null
    }

    /** 以 [pos]（WGS-84）为中心现画一张，存进缓存 */
    private suspend fun render(pos: LatLon, frame: PosFrame): TileCache.Tile? {
        val t0 = SystemClock.elapsedRealtime()
        val (gLat, gLon) = Gcj.fromWgs(pos.lat, pos.lon)
        // 静态图要的是 2 倍高清图：低一级、边长减半，覆盖范围和每像素米数与 SDK 出图一样
        val f = vd.renderSdk(gLat, gLon, ZOOM, MPP) ?: vd.fetchStatic(gLat, gLon, ZOOM.toInt() - 1)
        if (f == null) { lastError = "地图出图失败或截图校验没过（${vd.stats}）"; return null }
        val full = if (f.bitmap.config == Bitmap.Config.ARGB_8888) f.bitmap else f.bitmap.copy(Bitmap.Config.ARGB_8888, false)
        // 只要中间一块（中心不变）：上下各裁掉 LOGO_CUT 左右，高德标识在最下面，跟着裁掉
        val w = full.width.coerceAtMost(SIZE); val h = full.height.coerceAtMost(SIZE)
        val b = Bitmap.createBitmap(full, (full.width - w) / 2, (full.height - h) / 2, w, h)
        val px = IntArray(w * h)
        b.getPixels(px, 0, w, 0, 0, w, h)
        val payload = MapPush.raster(frame, pos, f.mPerPx, w, h, px)
        val ms = (SystemClock.elapsedRealtime() - t0).toDouble()
        buildMs = if (buildMs < 0) ms else buildMs * 0.7 + ms * 0.3
        bytes = if (bytes < 0) payload.size.toDouble() else bytes * 0.7 + payload.size * 0.3
        // debug 包留原图（裁过的，adb run-as 取 cache/map_last.png；最近 16 张另存 map_raw_00–15.png），对颜色阈值、调抹字用
        if (io.github.pathgao.s3gate.BuildConfig.DEBUG) runCatching {
            File(cacheDir, "map_last.png").outputStream().use { b.compress(Bitmap.CompressFormat.PNG, 100, it) }
            File(cacheDir, "map_raw_%02d.png".format(shots++ % 16)).outputStream().use { b.compress(Bitmap.CompressFormat.PNG, 100, it) }
        }
        val t = TileCache.Tile(pos, f.mPerPx, w, h, frame.id, payload)
        runCatching { tiles.put(t) }
        return t
    }

    /** 新路线、重连时让下一次定位就重画（缓存还在，能用就直接发缓存） */
    fun invalidate() { center = null }

    /** 状态一行：换图次数、缓存命中、预取、截图校验 */
    fun summary() = "换图 $swaps 次 缓存命中 $hits 预取 $prefetched 提前量 %.1f s 链路 %.1f KB/s".format(java.util.Locale.US, leadSec(), link.rate / 1000) +
        "；${vd.stats}"

    fun close() = vd.close()

    /** 车速（米/秒）、朝向（弧度，正北 0 顺时针）：从相邻两次定位算，平滑一下 */
    private class Motion {
        var speed = 0.0; var heading = 0.0
        private var last: LatLon? = null; private var at = 0L
        fun update(p: LatLon, now: Long) {
            val l = last
            if (l == null || now - at > 5_000) { last = p; at = now; speed = 0.0; return }
            val dt = (now - at) / 1000.0
            if (dt < 0.5) return
            val (dx, dy) = Local.offsetM(l, p)
            val d = hypot(dx, dy)
            // 超过 60 m/s 是定位跳变（演示路线开头、换定位源、隧道出口），不算车速
            if (d / dt > MAX_MPS) { last = p; at = now; speed = 0.0; return }
            speed = speed * 0.5 + d / dt * 0.5
            if (d > 2) heading = atan2(dx, dy)
            last = p; at = now
        }
    }

    companion object {
        /**
         * 推给仪表的图边长 1000 像素，16 级：杭州实测每像素 1.03 米，覆盖约 1.03 km 见方。仪表按每屏幕像素 1.15–1.25 米画
         * （docs/operation-logic.md 10.9），图比屏细，仪表是缩小着取样，不再把 2 米一格的台阶放大成锯齿（以前 600 像素、15 级、
         * 2.06 米一格）。高德 SDK 的线宽、字号按屏幕像素画，16 级的路网疏密和以前 15 级差不多（模拟器对比过）。
         * 不用 1200（原版 App 的尺寸）：仪表 PSRAM 剩得不多，换图时新旧两张同时在，1000 一张 250 KB，1200 要 360 KB
         */
        const val SIZE = 1000
        /** 虚拟屏上下各多出这么多像素再裁掉。高德标识贴着虚拟屏左下角，约 60 像素高 */
        const val LOGO_CUT = 100
        const val ZOOM = 16f
        /**
         * 要的每像素米数。以前按 AMap.getScalePerPixel 当成 16 级就是 1.03，其实那个数按手机屏幕密度算，虚拟屏上真实的比例
         * 小得多（模拟器 420 dpi：16 级真实 0.70–0.78 m/px，四角校验和红线实测），图只有约 0.75 km 见方、发给仪表的比例尺还是错的。
         * 现在按投影量出真实比例、调 zoom 到 1.03（约 15.5 级）
         */
        const val MPP = 1.03
        /** 车到圆屏最远处约 317 m（仪表每屏幕像素最多 1.25 米，车不在屏中心） */
        const val VIEW_M = 317.0
        /** 再留一点余量：定位误差、仪表外推 */
        const val SAFETY_M = 20.0
        /** 没实测时的估计：建图 1.5 s（模拟器 SDK 出图量级），一张约 40 KB（fc_*.log 里 type 3 的量级） */
        const val DEFAULT_BUILD_MS = 1_500.0
        const val DEFAULT_BYTES = 40_000.0
        const val MAX_MPS = 60.0
        /** 预取缓存上限：一张约 15–45 KB，32 MB 够几百张 */
        const val CACHE_BYTES = 32L * 1024 * 1024
    }
}

/** 局部平面近似（几公里内够准）：两点之间的东、北米数，沿方向走若干米 */
object Local {
    private fun k(lat: Double) = io.github.pathgao.s3gate.nav.ShotCheck.mPerDeg(lat)

    /** 从 [a] 到 [b] 的 (东, 北) 米数 */
    fun offsetM(a: LatLon, b: LatLon): Pair<Double, Double> {
        val (kLat, kLon) = k((a.lat + b.lat) / 2)
        return (b.lon - a.lon) * kLon to (b.lat - a.lat) * kLat
    }

    /** 从 [p] 沿 [heading]（弧度，正北 0 顺时针）走 [m] 米 */
    fun ahead(p: LatLon, heading: Double, m: Double): LatLon {
        val (kLat, kLon) = k(p.lat)
        return LatLon(p.lat + m * cos(heading) / kLat, p.lon + m * sin(heading) / kLon)
    }
}

/**
 * 什么时候换四色底图（A10）。图是正方形、正北朝上，车在图里偏离中心 (dx, dy) 米；圆屏要看到车周围 [MapFeeder.VIEW_M] 米，
 * 所以 |dx|、|dy| 都得小于「半边长 − 视野 − 余量」（[limitM]）。新图要 [leadSec] 秒才到仪表，那时车已经沿 [heading] 走了
 * 车速 × 提前量：现在或者到达时超限，就该现在换
 */
object MapLead {
    fun exitDue(dx: Double, dy: Double, heading: Double, speedMps: Double, leadSec: Double, limitM: Double): Boolean {
        if (limitM <= 0) return true
        val d = max(0.0, speedMps) * max(0.0, leadSec)
        val fx = dx + sin(heading) * d; val fy = dy + cos(heading) * d
        return max(abs(dx), abs(dy)) >= limitM || max(abs(fx), abs(fy)) >= limitM
    }

    /** 还能撑多少秒才得换（车速 0 时无穷大）：沿当前方向走到超限的距离 ÷ 车速 − 提前量；已经该换返回 0 */
    fun secondsLeft(dx: Double, dy: Double, heading: Double, speedMps: Double, leadSec: Double, limitM: Double): Double {
        if (exitDue(dx, dy, heading, speedMps, leadSec, limitM)) return 0.0
        if (speedMps <= 0) return Double.POSITIVE_INFINITY
        val sx = sin(heading); val sy = cos(heading)
        fun reach(p: Double, s: Double) = if (s > 1e-9) (limitM - p) / s else if (s < -1e-9) (-limitM - p) / s else Double.POSITIVE_INFINITY
        return minOf(reach(dx, sx), reach(dy, sy)) / speedMps - leadSec
    }
}

/**
 * 沿导航路线安排预取的四色底图（A10）：每 [STEP_M] 米一个节点（最后一个点也算），车往前 [AHEAD_M] 米以内的节点要先画好。
 *
 * 为什么不是 MotoNav 的 600 m：我们一张图只有 1.03 km 见方，圆屏视野 317 m + 余量 20 m，车离图中心 178 m 以内这张图才能用。
 * 节点间隔超过 2 × 178 = 356 m，两个节点中间就有一段哪张预取图都用不上，只能现画。所以取 350 m
 */
class RoutePlan(route: List<LatLon>) {
    private val origin = route.first()
    private val xy: List<Pair<Double, Double>> = route.map { Local.offsetM(origin, it) }
    private val cum = DoubleArray(xy.size)
    val length: Double
    /** 节点（WGS-84）和它在路线上的里程 */
    val nodes: List<LatLon>
    val nodeAt: List<Double>

    init {
        require(route.size >= 2)
        for (i in 1 until xy.size) cum[i] = cum[i - 1] + hypot(xy[i].first - xy[i - 1].first, xy[i].second - xy[i - 1].second)
        length = cum.last()
        require(length / STEP_M < 20_000)
        val at = mutableListOf<Double>()
        var s = 0.0
        while (s < length) { at += s; s += STEP_M }
        at += length
        nodeAt = at
        nodes = at.map { point(it) }
    }

    /** 路线上里程 [s] 处的点 */
    fun point(s: Double): LatLon {
        val t = s.coerceIn(0.0, length)
        var i = cum.indexOfFirst { it >= t }.coerceAtLeast(1)
        if (i >= xy.size) i = xy.size - 1
        val span = cum[i] - cum[i - 1]
        val f = if (span == 0.0) 0.0 else (t - cum[i - 1]) / span
        val x = xy[i - 1].first + (xy[i].first - xy[i - 1].first) * f
        val y = xy[i - 1].second + (xy[i].second - xy[i - 1].second) * f
        return Local.ahead(Local.ahead(origin, PI / 2, x), 0.0, y)
    }

    /**
     * 车在路线上走到哪了（里程，米）：投影到最近的段。[prev] 上次的里程（没有给负数），只在它附近 −150 m 到 +3 km 里找，
     * 路线自己交叉时不会跳到另一头；偏出路线 300 m 以上就全线重找
     */
    fun progress(p: LatLon, prev: Double): Double {
        val (px, py) = Local.offsetM(origin, p)
        var best = Double.MAX_VALUE; var res = max(prev, 0.0)
        for (i in 1 until xy.size) {
            if (prev >= 0 && (cum[i] < prev - 150 || cum[i - 1] > prev + 3_000)) continue
            val (ax, ay) = xy[i - 1]; val dx = xy[i].first - ax; val dy = xy[i].second - ay
            val l2 = dx * dx + dy * dy
            val t = if (l2 == 0.0) 0.0 else (((px - ax) * dx + (py - ay) * dy) / l2).coerceIn(0.0, 1.0)
            val e = hypot(ax + dx * t - px, ay + dy * t - py)
            if (e < best) { best = e; res = cum[i - 1] + (cum[i] - cum[i - 1]) * t }
        }
        if (prev >= 0 && best > 300) return progress(p, -1.0)
        return res
    }

    /** 里程 [progress] 时该备好的节点编号：车后面半个间隔到前面 [AHEAD_M]，近的在前 */
    fun targets(progress: Double): List<Int> =
        nodeAt.indices.filter { nodeAt[it] >= progress - STEP_M / 2 && nodeAt[it] <= progress + AHEAD_M }

    companion object {
        const val STEP_M = 350.0
        const val AHEAD_M = 800.0
    }
}

/**
 * 预取的四色底图存在手机里（A10）：一张一个文件（中心、每像素米数、宽高、出图时的坐标系号、type 3 载荷）。
 * 总大小超过 [maxBytes] 按最久没用的先删（LRU，用文件修改时间记最后一次用），超过 [MAX_AGE_MS] 的也删（地图会更新）。
 * 换坐标系（`#p` 原点变了）时只改载荷头里的坐标系号和左上角坐标，像素不用重画
 */
class TileCache(private val dir: File, private val maxBytes: Long, private val clock: () -> Long = System::currentTimeMillis) {
    class Tile(val center: LatLon, val mpp: Double, val w: Int, val h: Int, val frameId: Int, val payload: ByteArray) {
        /** 换到坐标系 [frame] 的载荷：头里 u16 坐标系号、i32 左上 x、i32 左上 y（米，见 Bulk.raster） */
        fun forFrame(frame: PosFrame): ByteArray {
            if (frame.id == frameId) return payload
            val (cx, cy) = frame.project(center.lat, center.lon)
            return patch(payload, frame.id, (cx / 10.0 - w / 2.0 * mpp).roundToInt(), (cy / 10.0 + h / 2.0 * mpp).roundToInt())
        }
    }

    private class Entry(val center: LatLon, val mpp: Double, val file: File)
    private var index: MutableMap<String, Entry>? = null

    private fun key(c: LatLon) = "t_%d_%d".format(floor(c.lat * 1e4).toLong(), floor(c.lon * 1e4).toLong())

    private fun idx(): MutableMap<String, Entry> = index ?: HashMap<String, Entry>().also { m ->
        dir.mkdirs()
        dir.listFiles { f -> f.name.endsWith(".bin") }?.forEach { f ->
            runCatching { DataInputStream(f.inputStream().buffered()).use { readHead(it) } }.getOrNull()
                ?.let { (c, mpp) -> m[f.name.removeSuffix(".bin")] = Entry(c, mpp, f) } ?: f.delete()
        }
        index = m
    }

    val size get() = idx().size
    val bytes get() = idx().values.sumOf { it.file.length() }

    /** 中心离 [c] 不到 25 米的那张（预取节点查重） */
    fun has(c: LatLon): Boolean = idx().values.any { e -> val (dx, dy) = Local.offsetM(e.center, c); hypot(dx, dy) < 25 }

    /** 中心离 [c] 东西、南北都不超过 [limitM] 的，读出来；读的时候记一次「用过」 */
    fun near(c: LatLon, limitM: Double): List<Tile> = idx().entries.filter { (_, e) ->
        val (dx, dy) = Local.offsetM(e.center, c); max(abs(dx), abs(dy)) <= limitM
    }.mapNotNull { (k, e) -> load(k, e) }

    private fun load(k: String, e: Entry): Tile? = runCatching {
        DataInputStream(e.file.inputStream().buffered()).use { s ->
            val (c, mpp) = readHead(s)
            val w = s.readInt(); val h = s.readInt(); val fid = s.readInt(); val n = s.readInt()
            val p = ByteArray(n); s.readFully(p)
            e.file.setLastModified(clock())
            Tile(c, mpp, w, h, fid, p)
        }
    }.getOrElse { e.file.delete(); idx().remove(k); null }

    fun put(t: Tile) {
        val k = key(t.center)
        val f = File(dir.also { it.mkdirs() }, "$k.bin")
        DataOutputStream(f.outputStream().buffered()).use { o ->
            o.writeInt(MAGIC); o.writeDouble(t.center.lat); o.writeDouble(t.center.lon); o.writeDouble(t.mpp)
            o.writeInt(t.w); o.writeInt(t.h); o.writeInt(t.frameId); o.writeInt(t.payload.size); o.write(t.payload)
        }
        f.setLastModified(clock())
        idx()[k] = Entry(t.center, t.mpp, f)
        trim()
    }

    /** 删过期的，再按最久没用的删到 [maxBytes] 以内 */
    fun trim() {
        val m = idx()
        val now = clock()
        m.entries.removeAll { (_, e) -> (now - e.file.lastModified() > MAX_AGE_MS).also { if (it) e.file.delete() } }
        var total = m.values.sumOf { it.file.length() }
        for ((k, e) in m.entries.sortedBy { it.value.file.lastModified() }) {
            if (total <= maxBytes) break
            total -= e.file.length(); e.file.delete(); m.remove(k)
        }
    }

    private fun readHead(s: DataInputStream): Pair<LatLon, Double> {
        require(s.readInt() == MAGIC)
        return LatLon(s.readDouble(), s.readDouble()) to s.readDouble()
    }

    companion object {
        private const val MAGIC = 0x53335431   // "S3T1"
        const val MAX_AGE_MS = 30L * 24 * 3600 * 1000

        fun patch(p: ByteArray, frame: Int, x0: Int, y0: Int): ByteArray {
            val o = p.copyOf()
            o[0] = frame.toByte(); o[1] = (frame shr 8).toByte()
            for (i in 0..3) { o[2 + i] = (x0 shr (8 * i)).toByte(); o[6 + i] = (y0 shr (8 * i)).toByte() }
            return o
        }
    }
}

/**
 * 链路实测速度（A10）：一份大块数据从排进队列到仪表回 `K` 确认用了多久。只算排进去时二进制队列是空的那些
 * （前面还有别的图在排队的，等待时间不算传输）。没测到按 [DEFAULT_BPS]（12 KB/s）
 */
class LinkRate {
    private class P(val bytes: Int, val at: Long)
    private val pending = HashMap<Long, P>()
    private var bps = -1.0
    val measured get() = bps > 0
    val rate get() = if (bps > 0) bps else DEFAULT_BPS

    fun start(type: Int, id: Int, bytes: Int, now: Long, queueIdle: Boolean) {
        val k = type.toLong() shl 32 or (id.toLong() and 0xFFFFFFFF)
        if (queueIdle) pending[k] = P(bytes, now) else pending.remove(k)
    }

    fun ack(type: Int, id: Int, now: Long) {
        val p = pending.remove(type.toLong() shl 32 or (id.toLong() and 0xFFFFFFFF)) ?: return
        val dt = now - p.at
        if (dt < 50 || dt > 60_000 || p.bytes < 2_000) return
        val s = p.bytes * 1000.0 / dt
        bps = if (bps < 0) s else bps * 0.7 + s * 0.3
    }

    /** [bytes] 字节估计要传多久（毫秒） */
    fun ms(bytes: Double): Double = bytes * 1000.0 / rate

    companion object { const val DEFAULT_BPS = 12_000.0 }
}
