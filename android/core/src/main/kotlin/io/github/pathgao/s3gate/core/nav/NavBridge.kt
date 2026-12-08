package io.github.pathgao.s3gate.core.nav

import io.github.pathgao.s3gate.core.gate.proto.MotoNav
import io.github.pathgao.s3gate.core.geo.PosFrame
import io.github.pathgao.s3gate.core.geo.haversineM
import kotlin.math.roundToInt

/** [NavBridge] 的一条输出：文字命令，或一张要画的文字图片（'B' 栏） */
sealed interface NavOut {
    /** [event] 为真的是「事件」（`#O`、`#J`），不进补发表（协议 1.7 的 sendEvent） */
    data class Text(val msg: String, val event: Boolean = false) : NavOut
    /** 'B' 栏 [slot] 画 [text]；null = 清空这一栏 */
    data class Image(val slot: Int, val text: String?) : NavOut
}

/** 给界面看的导航现状 */
data class NavView(
    val active: Boolean = false,
    val dir: MotoNav.Dir? = null,
    val distM: Int = 0,
    val road: String? = null,
    val remainM: Int = 0,
    val remainS: Int = 0,
    val lights: Int = 0,
    val etaHhmm: Int = 0,
    val rerouting: Boolean = false,
    val arrived: Boolean = false,
    /** 巡航中（G6） */
    val cruising: Boolean = false,
    /** 高德建议的更快路线省几分钟，0 = 没有（G3） */
    val faster: Int = 0,
)

/**
 * 导航桥（设计文档 5.2、协议 2.1–2.4）：导航引擎的回调序列 → MotoNav 原命令。纯函数 + 状态，时间由调用方给。
 * 对着协议表写，不看 MotoNav App 的代码。
 *
 * - 环岛 `#SC`：变了才发，排在同一次的方向距离前面（仪表先知道是环岛再画箭头）；到达时收起
 * - 方向距离：每次 Info 发真实值；两次之间每 100 ms（[tick]）按车速推算距离，只在车速 > 0.5 m/s、离上次真实值 < 1.2 秒时；
 *   和上一条一样不发
 * - `#k`：前方 500–1000 米（按车速留 20 秒）内带限速的电子眼，100 ms 节拍上值变才发；经过、跟了 90 秒、电子眼没了发 `#k`
 * - `#j`：车道变了才发
 * - `#e`：变了才发，最多 3 秒一条（红绿灯数变了马上发）
 * - `#g`：前方红绿灯 ≤ 300 米时发（10 米取整，推算），离开范围发一次 `#g`
 * - `#y` `#h` `#x`：照引擎的事；`#h` 30 秒后自动发 `#h` 收起
 * - `#u`：新路线、路况更新、每 60 秒，变了才发
 * - `#c`：电子眼和道路安全提示（G1，图标 16–25）合在一起按距离取最近 10 个，位置换到 `#p` 的坐标系（[frame]），变了才发；
 *   安全提示 20 秒没再报就去掉
 * - 巡航（G6）：`#z,1` 开、`#z,0` + `C` 关；巡航中只发 `#c`、`#k`，不发方向、行程
 * - 到达：`#O` 统计（事件）→ `A,0`；结束导航：`C`
 * - 路名栏 0：「进入 X」/「沿 X 直行」，变了才画；底部栏 1：剩余·到达·红绿灯，最多 10 秒画一次
 *
 * [clock] 给手机本地时间的「时*100+分」（`#e` 的到达时刻要按本地时间算）；[frame] 给 `#p` 用的同一个坐标系，还没定位过是 null
 */
class NavBridge(
    private val clock: (Long) -> Int,
    private val frame: () -> PosFrame?,
) {
    var view = NavView(); private set

    private var active = false
    private var arrived = false
    // 方向距离
    private var dir = MotoNav.Dir.S
    private var angle: Int? = null
    private var realDist = 0
    private var realAt = 0L
    private var speed = 0f
    private var lastNav: String? = null
    private var ring = MotoNav.RING_OFF
    private var lastRing: String? = null
    // 行程
    private var routeLen = 0
    private var remain = 0
    private var lastTrip: String? = null
    private var tripAt = -1_000_000L
    private var tripLights = -1
    private var startAt = 0L
    private var maxKmh = 0f
    private var travelled = 0.0
    private var lastLoc: NavEvent.Loc? = null
    // 红绿灯
    private var lightsAlong = emptyList<Int>()
    private var lastLight: String? = null
    // 电子眼
    private var cams = emptyList<NavEvent.Cam>()
    private var camsAt = 0L
    private var trackCam: NavEvent.Cam? = null
    private var trackSince = 0L
    private var lastLimit: String? = null
    private var lastCams: String? = null
    /** 道路安全提示：位置键 → (提示, 收到时刻) */
    private val facs = LinkedHashMap<String, Pair<NavEvent.Cam, Long>>()
    private var cruising = false
    // 车道、路况、提示条
    private var lastLanes: String? = null
    private var jams = emptyList<MotoNav.Jam>()
    private var lastJams: String? = null
    private var jamsAt = 0L
    private var fasterAt = 0L
    private var rerouting = false
    private var gpsWeak: Boolean? = null
    // 文字图片
    private var road: String? = null
    private var bottom: String? = null
    private var bottomAt = -1_000_000L
    // #SA 导航心跳：高德最近一次回调（导航信息或定位）的时间、上次发心跳的时间
    private var engineAt = 0L
    private var aliveAt = -1_000_000L

    fun on(e: NavEvent): List<NavOut> {
        val out = mutableListOf<NavOut>()
        when (e) {
            is NavEvent.Route -> {
                if (!active) start(e.t)
                routeLen = e.lengthM
                lightsAlong = along(e.pts, e.lights)
                jams = e.jams
                jamsAt = e.t
                traffic(out, e.t, force = true)
            }
            is NavEvent.Info -> info(e, out)
            is NavEvent.Loc -> {
                engineAt = e.t
                lastLoc?.let { p -> if (e.t > p.t) travelled += haversineM(p.pos.lat, p.pos.lon, e.pos.lat, e.pos.lon) }
                lastLoc = e
                speed = e.speedMps
                maxKmh = maxOf(maxKmh, e.speedMps * 3.6f)
            }
            is NavEvent.Lanes -> if (active) {
                val m = if (e.bg.isEmpty()) MotoNav.LANES_OFF else MotoNav.lanes(e.bg.map { if (it == 255) 0xF else it }, e.front.map { if (it == 255) 0xF else it })
                if (m != lastLanes) { out += NavOut.Text(m); lastLanes = m }
            }
            is NavEvent.Cameras -> if (active || cruising) { cams = e.cams; camsAt = e.t; camsMsg(out, e.t); limit(out, e.t) }
            is NavEvent.Facilities -> if (active || cruising) {
                if (e.replace) facs.clear()
                e.items.forEach { facs[facKey(it)] = it to e.t }
                camsMsg(out, e.t)
            }
            is NavEvent.Cruise -> cruise(e, out)
            is NavEvent.Traffic -> if (active) { jams = e.jams; traffic(out, e.t, force = true) }
            is NavEvent.Rerouting -> if (active && e.on != rerouting) {
                rerouting = e.on
                out += NavOut.Text(MotoNav.rerouting(e.on))
                if (e.on && fasterAt != 0L) { fasterAt = 0; out += NavOut.Text(MotoNav.FASTER_OFF); view = view.copy(faster = 0) }
                view = view.copy(rerouting = e.on)
            }
            is NavEvent.Faster -> if (active) {
                if (e.min > 0) { fasterAt = e.t; out += NavOut.Text(MotoNav.faster(e.min)); view = view.copy(faster = e.min) }
                else if (fasterAt != 0L) { fasterAt = 0; out += NavOut.Text(MotoNav.FASTER_OFF); view = view.copy(faster = 0) }
            }
            is NavEvent.GpsWeak -> if (active && e.weak != gpsWeak) { gpsWeak = e.weak; out += NavOut.Text(MotoNav.gpsWeak(e.weak)) }
            is NavEvent.Waypoint -> if (active) out += NavOut.Text(MotoNav.WAYPOINT, event = true)
            is NavEvent.Arrived -> if (active && !arrived) {
                arrived = true
                val min = ((e.t - startAt) / 60_000).toInt()
                out += NavOut.Text(MotoNav.stats(travelled.roundToInt(), min, maxKmh.roundToInt()), event = true)
                if (lastRing != null && lastRing != MotoNav.RING_OFF) { out += NavOut.Text(MotoNav.RING_OFF); lastRing = MotoNav.RING_OFF }
                out += NavOut.Text(MotoNav.ARRIVE)
                lastNav = MotoNav.ARRIVE
                view = view.copy(dir = MotoNav.Dir.A, distM = 0, arrived = true)
            }
            is NavEvent.Ended -> if (active) {
                out += NavOut.Text(MotoNav.CLEAR)
                out += NavOut.Image(MotoNav.Slot.ROAD, null)
                out += NavOut.Image(MotoNav.Slot.BOTTOM, null)
                reset()
            }
        }
        return out
    }

    /** 每 100 ms：推算距离、测速牌、红绿灯、`#h` 收起、每 60 秒的路况 */
    fun tick(t: Long): List<NavOut> {
        if (cruising) return mutableListOf<NavOut>().also { limit(it, t); expireFacs(it, t) }
        if (!active || arrived) return emptyList()
        val out = mutableListOf<NavOut>()
        alive(out, t)
        if (speed > 0.5f && t - realAt in 1..1199) {
            val d = (realDist - speed * (t - realAt) / 1000f).roundToInt().coerceAtLeast(0)
            emitNav(out, d)
        }
        limit(out, t)
        light(out, t)
        if (fasterAt != 0L && t - fasterAt >= FASTER_MS) { fasterAt = 0; out += NavOut.Text(MotoNav.FASTER_OFF); view = view.copy(faster = 0) }
        expireFacs(out, t)
        if (t - jamsAt >= JAMS_EVERY_MS) { jamsAt = t; traffic(out, t, force = false) }
        return out
    }

    /** 重连后补发（协议 1.7「最近状态」）：方向距离、行程、车道、路况、电子眼、提示条和两张路名图 */
    fun resend(): List<NavOut> {
        if (cruising) return listOfNotNull(MotoNav.cruise(true), lastCams, lastLimit).map { NavOut.Text(it) }
        if (!active) return emptyList()
        val out = mutableListOf<NavOut>()
        listOfNotNull(lastRing?.takeIf { it != MotoNav.RING_OFF }, lastNav, lastTrip, lastLanes, lastJams, lastCams, lastLimit, lastLight).forEach { out += NavOut.Text(it) }
        if (rerouting) out += NavOut.Text(MotoNav.rerouting(true))
        gpsWeak?.takeIf { it }?.let { out += NavOut.Text(MotoNav.gpsWeak(true)) }
        road?.let { out += NavOut.Image(MotoNav.Slot.ROAD, it) }
        bottom?.let { out += NavOut.Image(MotoNav.Slot.BOTTOM, it) }
        return out
    }

    val isActive get() = active
    val isCruising get() = cruising

    /** 离下一个路口的距离（推算后），给通知转发判断「快到路口不打扰」（设计文档 5.3） */
    fun nextTurnM(): Int? = if (active && !arrived && dir != MotoNav.Dir.S) view.distM else null

    private fun start(t: Long) {
        active = true; startAt = t; maxKmh = 0f; travelled = 0.0; arrived = false
    }

    private fun reset() {
        active = false; arrived = false; lastNav = null; ring = MotoNav.RING_OFF; lastRing = null; lastTrip = null; tripLights = -1; tripAt = -1_000_000L
        lastLight = null; cams = emptyList(); trackCam = null; lastLimit = null; lastCams = null; lastLanes = null
        jams = emptyList(); lastJams = null; fasterAt = 0; rerouting = false; gpsWeak = null; road = null; bottom = null
        facs.clear(); cruising = false; camsAt = 0
        engineAt = 0L; aliveAt = -1_000_000L
        bottomAt = -1_000_000L; lightsAlong = emptyList(); lastLoc = null; speed = 0f
        view = NavView()
    }

    private fun info(e: NavEvent.Info, out: MutableList<NavOut>) {
        if (!active) start(e.t)
        if (arrived) return
        val (d, a) = Maneuver.of(e.icon)
        dir = d; angle = a
        ring = Maneuver.ring(e.icon)
        realDist = e.stepRemainM.coerceAtLeast(0); realAt = e.t
        engineAt = e.t
        remain = e.pathRemainM
        if (routeLen < remain) routeLen = remain
        emitNav(out, realDist)
        alive(out, e.t)
        // #e
        val eta = etaOf(e.t, e.pathRemainS)
        val trip = MotoNav.trip(e.pathRemainM, eta, e.lights)
        if (trip != lastTrip && (e.t - tripAt >= TRIP_MIN_MS || e.lights != tripLights)) {
            out += NavOut.Text(trip); lastTrip = trip; tripAt = e.t; tripLights = e.lights
        }
        // 路名、底部信息
        val r = Maneuver.roadText(d, e.nextRoad, e.curRoad)
        if (r != road) { road = r; out += NavOut.Image(MotoNav.Slot.ROAD, r) }
        val b = bottomText(e.pathRemainM, eta, e.lights)
        if (b != bottom && e.t - bottomAt >= BOTTOM_MIN_MS) { bottom = b; bottomAt = e.t; out += NavOut.Image(MotoNav.Slot.BOTTOM, b) }
        light(out, e.t)
        view = view.copy(active = true, dir = d, distM = realDist, road = r, remainM = e.pathRemainM, remainS = e.pathRemainS,
            lights = e.lights, etaHhmm = eta, arrived = false)
    }

    /**
     * #SA 导航心跳（S3 扩展）：高德 [ENGINE_FRESH_MS] 内还回调过（导航信息或定位），就每 [ALIVE_EVERY_MS] 发一条。
     * 方向距离消息内容不变不发（1 公里以上按 100 米取整），仪表没法靠它判断高德还在不在；
     * 高德不回调了心跳就停，仪表 6 秒没收到就显示「数据中断」。原版固件不认 #SA，当不认识的消息丢掉。
     */
    private fun alive(out: MutableList<NavOut>, t: Long) {
        if (t - engineAt > ENGINE_FRESH_MS || t - aliveAt < ALIVE_EVERY_MS) return
        out += NavOut.Text(MotoNav.NAV_ALIVE); aliveAt = t
    }

    private fun emitNav(out: MutableList<NavOut>, distM: Int) {
        // 第一次不是环岛不用发（仪表开机就是「不是环岛」）
        if (ring != (lastRing ?: MotoNav.RING_OFF)) { out += NavOut.Text(ring); lastRing = ring }
        val m = MotoNav.nav(dir, distM, angle)
        if (m != lastNav) { out += NavOut.Text(m); lastNav = m }
        view = view.copy(distM = distM)
    }

    private fun etaOf(t: Long, remainS: Int): Int {
        val now = clock(t)
        val mins = (now / 100) * 60 + now % 100 + (remainS + 30) / 60
        return (mins / 60 % 24) * 100 + mins % 60
    }

    private fun bottomText(remainM: Int, eta: Int, lights: Int): String {
        val km = if (remainM >= 1000) "%.1f 公里".format(remainM / 1000.0) else "$remainM 米"
        return "剩 $km · ${eta / 100}:${"%02d".format(eta % 100)} 到 · $lights 个红绿灯"
    }

    /** 已走（从路线起点算，含推算）。没有路线长度时 null */
    private fun progress(t: Long): Double? {
        if (routeLen <= 0) return null
        val dr = if (speed > 0.5f && t - realAt in 1..1199) speed * (t - realAt) / 1000.0 else 0.0
        return routeLen - remain + dr
    }

    private fun light(out: MutableList<NavOut>, t: Long) {
        val p = progress(t)
        val next = if (p == null) null else lightsAlong.map { it - p }.filter { it > 0 }.minOrNull()
        val m = when {
            next != null && next <= LIGHT_MAX_M -> MotoNav.light(next.roundToInt())
            lastLight != null && lastLight != MotoNav.LIGHT_OFF -> MotoNav.LIGHT_OFF
            else -> null
        }
        if (m != null && m != lastLight) { out += NavOut.Text(m); lastLight = m }
    }

    private fun limit(out: MutableList<NavOut>, t: Long) {
        val reach = (speed * 20).coerceIn(500f, 1000f)
        val age = t - camsAt
        // 推算：电子眼距离是收到时的，按车速往前减
        fun dist(c: NavEvent.Cam) = c.distM - speed * age / 1000f
        var tc = trackCam
        if (tc != null && (dist(tc) <= 0 || t - trackSince >= CAM_TRACK_MS || cams.none { it.pos == tc!!.pos })) tc = null
        if (tc == null) {
            tc = cams.filter { it.limit > 0 && dist(it) > 0 && dist(it) <= reach }.minByOrNull { dist(it) }
            if (tc != null) trackSince = t
        }
        trackCam = tc
        val m = if (tc != null) MotoNav.limit(tc.limit, dist(tc).roundToInt()) else if (lastLimit != null && lastLimit != MotoNav.LIMIT_OFF) MotoNav.LIMIT_OFF else null
        if (m != null && m != lastLimit) { out += NavOut.Text(m); lastLimit = m }
    }

    /** 巡航开关。开巡航前导航要先结束（PhoneHub 保证两者互斥） */
    private fun cruise(e: NavEvent.Cruise, out: MutableList<NavOut>) {
        if (e.on == cruising || (e.on && active)) return
        if (e.on) {
            cruising = true
            out += NavOut.Text(MotoNav.cruise(true))
            view = NavView(cruising = true)
        } else {
            out += NavOut.Text(MotoNav.cruise(false))
            out += NavOut.Text(MotoNav.CLEAR)
            reset()
        }
    }

    private fun facKey(c: NavEvent.Cam) = "${(c.pos.lat * 1e4).roundToInt()},${(c.pos.lon * 1e4).roundToInt()},${c.icon}"

    private fun expireFacs(out: MutableList<NavOut>, t: Long) {
        if (facs.values.removeAll { t - it.second >= FAC_KEEP_MS }) camsMsg(out, t)
    }

    private fun camsMsg(out: MutableList<NavOut>, t: Long) {
        val fr = frame() ?: return
        // 电子眼和安全提示按（推算后的）距离排，最近的 10 个
        val all = cams.map { it to it.distM - speed * (t - camsAt) / 1000f } +
            facs.values.map { (c, at) -> c to c.distM - speed * (t - at) / 1000f }
        val m = MotoNav.cams(fr.id, all.sortedBy { it.second }.map { it.first }.map {
            val (x, y) = fr.project(it.pos.lat, it.pos.lon)
            MotoNav.Cam((x / 10).toInt(), (y / 10).toInt(), it.limit, it.icon)
        })
        if (m != lastCams) { out += NavOut.Text(m); lastCams = m }
    }

    private fun traffic(out: MutableList<NavOut>, t: Long, force: Boolean) {
        val m = MotoNav.traffic(jams)
        if (m != lastJams && (force || m != lastJams)) { out += NavOut.Text(m); lastJams = m }
    }

    companion object {
        const val TRIP_MIN_MS = 3_000L
        const val BOTTOM_MIN_MS = 10_000L
        const val LIGHT_MAX_M = 300
        const val CAM_TRACK_MS = 90_000L
        const val FASTER_MS = 30_000L
        const val JAMS_EVERY_MS = 60_000L
        const val ALIVE_EVERY_MS = 2_000L
        const val ENGINE_FRESH_MS = 4_000L
        /** 安全提示多久没再报就去掉 */
        const val FAC_KEEP_MS = 20_000L

        /** 每个点投到折线上，返回离起点的米数（只取离折线 50 米以内的） */
        fun along(pts: List<LatLon>, marks: List<LatLon>): List<Int> {
            if (pts.size < 2 || marks.isEmpty()) return emptyList()
            val cum = DoubleArray(pts.size)
            for (i in 1 until pts.size) cum[i] = cum[i - 1] + haversineM(pts[i - 1].lat, pts[i - 1].lon, pts[i].lat, pts[i].lon)
            return marks.mapNotNull { m ->
                var best = Double.MAX_VALUE; var at = 0.0
                for (i in 1 until pts.size) {
                    val a = pts[i - 1]; val b = pts[i]
                    // 局部平面近似，米
                    val kx = 111320.0 * Math.cos(Math.toRadians(a.lat)); val ky = 110574.0
                    val bx = (b.lon - a.lon) * kx; val by = (b.lat - a.lat) * ky
                    val px = (m.lon - a.lon) * kx; val py = (m.lat - a.lat) * ky
                    val l2 = bx * bx + by * by
                    val u = if (l2 == 0.0) 0.0 else ((px * bx + py * by) / l2).coerceIn(0.0, 1.0)
                    val d = Math.hypot(px - u * bx, py - u * by)
                    if (d < best) { best = d; at = cum[i - 1] + u * Math.sqrt(l2) }
                }
                if (best <= 50) at.roundToInt() else null
            }.sorted()
        }
    }
}
