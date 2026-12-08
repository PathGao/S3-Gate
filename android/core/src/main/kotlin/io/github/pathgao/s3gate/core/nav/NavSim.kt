package io.github.pathgao.s3gate.core.nav

import io.github.pathgao.s3gate.core.gate.proto.MotoNav
import kotlin.math.cos
import kotlin.math.roundToInt
import kotlin.math.sin

/**
 * 模拟导航（设计文档 M3）：沿一条事先写好的路线匀速走，每秒产出和高德回调同样形状的 [NavEvent]。
 * 没有高德 Key、在模拟器上、单测和 `--replay` 出图都用它。真高德的模拟导航（NaviType.EMULATOR）要 Key，走 NavEngineAmap。
 */
class NavSim(
    private val origin: LatLon,
    private val legs: List<Leg>,
    speedMps: Float = 10f,
    /** 第一段的朝向，度 */
    private val heading0: Double = 0.0,
) {
    /**
     * 一段路：长 [lengthM]，走完时做 [icon]（高德 IconType）转进 [turn] 度后的下一段。[road] 这一段的路名。
     * [lanes] 这段最后 300 米显示的车道（背景码, 推荐码）；[lightsAt] 这段上红绿灯离段起点的米数；[cams] 电子眼（离段起点米数, 限速, 图标）
     */
    data class Leg(
        val lengthM: Int, val road: String, val icon: Int, val turn: Double,
        val lanes: Pair<List<Int>, List<Int>>? = null,
        val lightsAt: List<Int> = emptyList(),
        val cams: List<Triple<Int, Int, Int>> = emptyList(),
        val jam: Int = 0,
    )

    private val starts: IntArray
    val lengthM: Int
    private val pts = mutableListOf<LatLon>()

    init {
        starts = IntArray(legs.size)
        var s = 0
        legs.forEachIndexed { i, l -> starts[i] = s; s += l.lengthM }
        lengthM = s
        var h = heading0
        var p = origin
        pts += p
        legs.forEach { l -> p = move(p, h, l.lengthM.toDouble()); pts += p; h += l.turn }
    }

    private var lastT = -1L
    private var s = 0.0
    private var done = false

    /** 车速 m/s，可以中途改（G12 模拟调速）；[paused] 时原地不动、车速报 0 */
    var speedMps: Float = speedMps
    var paused = false
    private var lanesOn = false

    /** 第 [s] 米处的位置和朝向 */
    fun at(s: Double): Pair<LatLon, Double> {
        var h = heading0
        legs.forEachIndexed { i, l ->
            val a = starts[i]
            if (s <= a + l.lengthM || i == legs.lastIndex) return move(pts[i], h, (s - a).coerceIn(0.0, l.lengthM.toDouble())) to h
            h += l.turn
        }
        return origin to heading0
    }

    fun route(t: Long): NavEvent.Route {
        val lights = legs.flatMapIndexed { i, l -> l.lightsAt.map { at(starts[i] + it.toDouble()).first } }
        val jams = legs.mapIndexedNotNull { i, l -> if (l.jam >= 2) MotoNav.Jam(starts[i], starts[i] + l.lengthM, l.jam) else null }
        return NavEvent.Route(t, pts.toList(), lengthM, lights, jams)
    }

    /** 每秒调一次。第一次调时开始走；走完发 [NavEvent.Arrived]，之后什么都不发 */
    fun step(t: Long): List<NavEvent> {
        if (done) return emptyList()
        if (lastT >= 0 && !paused) s = (s + (t - lastT) / 1000.0 * speedMps).coerceAtMost(lengthM.toDouble())
        lastT = t
        val v = if (s >= lengthM || paused) 0f else speedMps
        val (pos, h) = at(s)
        val out = mutableListOf<NavEvent>()
        out += NavEvent.Loc(t, pos, v, ((h % 360 + 360) % 360).toFloat())
        if (s >= lengthM) { done = true; out += NavEvent.Arrived(t); return out }
        val i = legs.indices.last { starts[it] <= s }
        val l = legs[i]
        val stepRemain = (starts[i] + l.lengthM - s).roundToInt()
        val remain = (lengthM - s).roundToInt()
        val lightsLeft = legs.flatMapIndexed { k, g -> g.lightsAt.map { starts[k] + it } }.count { it > s }
        val next = legs.getOrNull(i + 1)?.road
        out += NavEvent.Info(t, if (i == legs.lastIndex) 15 else l.icon, stepRemain, remain, (remain / speedMps.coerceAtLeast(0.5f)).roundToInt(), lightsLeft,
            next, l.road)
        val wantLanes = l.lanes != null && stepRemain <= 300
        if (wantLanes != lanesOn) {
            lanesOn = wantLanes
            out += if (wantLanes) NavEvent.Lanes(t, l.lanes!!.first, l.lanes.second) else NavEvent.Lanes(t, emptyList(), emptyList())
        }
        val cams = legs.flatMapIndexed { k, g -> g.cams.map { (off, lim, icon) -> Triple(starts[k] + off, lim, icon) } }
            .filter { it.first > s && it.first - s <= 1500 }
            .map { (at, lim, icon) -> NavEvent.Cam(at(at.toDouble()).first, icon, lim, (at - s).roundToInt()) }
        out += NavEvent.Cameras(t, cams)
        return out
    }

    companion object {
        /** 从 [p] 朝 [hdg] 度走 [m] 米（平面近似，几公里内够用） */
        fun move(p: LatLon, hdg: Double, m: Double): LatLon {
            val r = Math.toRadians(hdg)
            return LatLon(p.lat + m * cos(r) / 110574.0, p.lon + m * sin(r) / (111320.0 * cos(Math.toRadians(p.lat))))
        }

        /**
         * 演示路线（杭州西湖东岸一圈，约 3.2 km，36 km/h 走 5 分多钟）：右转、左前、左转、掉头、到达，
         * 带车道、红绿灯、一个 60 限速的测速电子眼、一段缓行
         */
        fun demo(speedMps: Float = 10f) = NavSim(
            LatLon(30.2465, 120.1555), listOf(
                Leg(700, "南山路", 3, 90.0, lanes = listOf(0, 0, 3, 3) to listOf(0xF, 0xF, 3, 3), lightsAt = listOf(690)),
                Leg(900, "解放路", 4, -45.0, lightsAt = listOf(400), cams = listOf(Triple(600, 60, 2)), jam = 2),
                Leg(800, "中河中路", 2, -90.0, lanes = listOf(1, 0, 0) to listOf(1, 0xF, 0xF), lightsAt = listOf(790)),
                Leg(500, "庆春路", 8, 180.0),
                Leg(300, "庆春路", 15, 0.0),
            ), speedMps, heading0 = 0.0,
        )
    }
}
