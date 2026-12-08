package io.github.pathgao.s3gate.core.route

import io.github.pathgao.s3gate.core.nav.LatLon
import kotlin.math.abs

/**
 * 分享来的原路线（G16），GCJ-02。[roads] 是按顺序的每条路在 [pts] 里的起止下标（含两头），挑途经点用；拿不到时为空，按路程均分。
 * 原路线怎么拿到见 [OriginalRouteSource]：现在没有实现（要用高德网页内部接口，用户还没批准）。
 */
data class OriginalRoute(
    val pts: List<LatLon>,
    val roads: List<Road> = emptyList(),
    val lengthM: Int = 0,
    val timeS: Int = 0,
    val lights: Int = 0,
) {
    data class Road(val name: String, val first: Int, val last: Int)
}

/** 按分享路线走（G16）要用的几何：沿路挑途经点、偏航后从前方回到原路线、SDK 路线和原路线的吻合度 */
object ShareFollow {
    /** 高德驾车算路最多 16 个途经点，留一个 */
    const val MAX_VIA = 15
    /** 离起点（当前位置）、终点这么近的途经点不要：高德会绕一下去「到达」它 */
    const val END_GAP_M = 300.0
    /** 长路每这么远多放一个 */
    const val LONG_ROAD_M = 6_000.0
    /** 短于这个的路不单独放 */
    const val SHORT_ROAD_M = 120.0

    /**
     * 从路程 [from] 往后挑途经点：先每条路中间一个、长路每 [LONG_ROAD_M] 加一个作候选；候选多于 [max] 时，
     * 把剩下的路程等分成 max+1 份，每个等分点挑离它最近、还没用过的候选。没有分路信息时直接取等分点。
     */
    fun pickVias(line: RouteLine, roads: List<OriginalRoute.Road>, from: Double, max: Int = MAX_VIA): List<LatLon> {
        val start = from.coerceAtLeast(0.0)
        val end = line.length
        val lo = start + END_GAP_M; val hi = end - END_GAP_M
        if (hi <= lo || max <= 0) return emptyList()
        val cand = ArrayList<Double>()
        for (r in roads) {
            if (r.first !in line.along.indices || r.last !in line.along.indices || r.last <= r.first) continue
            val a = line.along[r.first]; val b = line.along[r.last]
            val len = b - a
            if (len < SHORT_ROAD_M) continue
            val n = 1 + (len / LONG_ROAD_M).toInt()
            for (k in 0 until n) cand += a + len * (2 * k + 1) / (2 * n)
        }
        val inRange = cand.filter { it in lo..hi }.sorted()
        val chosen: List<Double> = when {
            roads.isEmpty() -> {
                val n = minOf(max, ((hi - lo) / LONG_ROAD_M).toInt() + 1)
                (1..n).map { lo + (hi - lo) * it / (n + 1) }
            }
            inRange.size <= max -> inRange
            else -> {
                val used = BooleanArray(inRange.size)
                val out = ArrayList<Double>()
                for (k in 1..max) {
                    val target = start + (end - start) * k / (max + 1)
                    var bi = -1; var bd = Double.MAX_VALUE
                    for (i in inRange.indices) if (!used[i] && abs(inRange[i] - target) < bd) { bd = abs(inRange[i] - target); bi = i }
                    if (bi >= 0) { used[bi] = true; out += inRange[bi] }
                }
                out.sorted()
            }
        }
        return chosen.map { line.pointAt(it) }
    }

    /** SDK 路线和原路线的吻合度：原路线 [from] 往后每 [step] 米取一点，离 SDK 路线不超过 [tol] 米算吻合 */
    data class Match(val ratio: Double, val offM: Int) {
        val percent get() = (ratio * 100).toInt()
    }

    fun match(orig: RouteLine, sdk: List<LatLon>, from: Double = 0.0, step: Double = 40.0, tol: Double = 45.0): Match {
        if (sdk.size < 2) return Match(0.0, (orig.length - from).coerceAtLeast(0.0).toInt())
        val s = RouteLine(sdk)
        var ok = 0; var all = 0
        var d = from + step / 2
        while (d < orig.length - step / 2) {
            if (s.distance(orig.pointAt(d), tol) <= tol) ok++
            all++
            d += step
        }
        if (all == 0) return Match(1.0, 0)
        return Match(ok.toDouble() / all, ((all - ok) * step).toInt())
    }

    /**
     * 跟着原路线走的进度。只在离原路线 [NEAR_M] 以内时更新，一次最多往前跳 [JUMP_M]（路线自己交叉、并行时别跳错）；只进不退。
     * 偏航后从「进度往回一点」以后找离车最近的原路线点作为回归点，只用它前面的途经点重算，不会被拽回去补走跳过的那段。
     */
    class Tracker(val route: OriginalRoute, startAt: LatLon? = null) {
        val line = RouteLine(route.pts)
        var progress = 0.0
            private set

        init {
            startAt?.let { p -> line.nearest(p)?.takeIf { it.off <= START_NEAR_M }?.let { progress = it.along } }
        }

        fun onFix(p: LatLon) {
            val h = line.nearest(p, progress - BACK_M, progress + JUMP_M) ?: return
            if (h.off <= NEAR_M && h.along > progress) progress = h.along
        }

        /** 偏航后的回归点路程：进度往回 [BACK_M] 以后、离 [p] 最近的原路线点 */
        fun rejoin(p: LatLon): Double = line.nearest(p, (progress - BACK_M).coerceAtLeast(0.0))?.along ?: progress

        /** 偏航重算用的途经点：只要回归点以后的 */
        fun viasAhead(p: LatLon, max: Int = MAX_VIA): List<LatLon> = pickVias(line, route.roads, rejoin(p), max)

        /** 开始导航时的途经点：从当前位置在原路线上的位置往后（离原路线太远就从头） */
        fun viasFromStart(max: Int = MAX_VIA): List<LatLon> = pickVias(line, route.roads, progress, max)

        fun match(sdk: List<LatLon>) = match(line, sdk, progress)

        companion object {
            const val NEAR_M = 60.0
            const val JUMP_M = 3_000.0
            const val BACK_M = 50.0
            const val START_NEAR_M = 300.0
        }
    }
}
