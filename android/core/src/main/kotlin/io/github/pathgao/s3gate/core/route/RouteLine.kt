package io.github.pathgao.s3gate.core.route

import io.github.pathgao.s3gate.core.nav.LatLon
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.hypot

/**
 * 一条折线在局部平面上的样子（G16）：以第一个点为原点，x 向东、y 向北，单位米。几十公里内误差千分之几，挑途经点、算吻合度够用。
 * 坐标系由调用方保证一致（分享路线和高德 SDK 路线都是 GCJ-02；仪表那边另按 WGS-84 发）。
 */
class RouteLine(val pts: List<LatLon>) {
    private val lat0 = pts.firstOrNull()?.lat ?: 0.0
    private val lon0 = pts.firstOrNull()?.lon ?: 0.0
    private val kx = cos(lat0 * PI / 180) * 111_320.0
    private val x = DoubleArray(pts.size) { (pts[it].lon - lon0) * kx }
    private val y = DoubleArray(pts.size) { (pts[it].lat - lat0) * KY }
    /** 每个点离起点的路程，米 */
    val along = DoubleArray(pts.size).also { a -> for (i in 1 until pts.size) a[i] = a[i - 1] + hypot(x[i] - x[i - 1], y[i] - y[i - 1]) }
    val length get() = if (along.isEmpty()) 0.0 else along.last()

    fun xy(p: LatLon) = (p.lon - lon0) * kx to (p.lat - lat0) * KY

    /** 投影结果：[along] 路程，[off] 离线距离，米 */
    data class Hit(val along: Double, val off: Double)

    /** 路线上离 [p] 最近的点；只看路程在 [from, to] 之间的段。没有段时 null */
    fun nearest(p: LatLon, from: Double = 0.0, to: Double = Double.MAX_VALUE): Hit? {
        if (pts.size < 2) return null
        val (px, py) = xy(p)
        var best: Hit? = null
        for (i in 0 until pts.size - 1) {
            if (along[i + 1] < from || along[i] > to) continue
            val dx = x[i + 1] - x[i]; val dy = y[i + 1] - y[i]
            val l2 = dx * dx + dy * dy
            var t = if (l2 > 0) ((px - x[i]) * dx + (py - y[i]) * dy) / l2 else 0.0
            // 限在 [from, to] 里
            val segLen = along[i + 1] - along[i]
            if (segLen > 0) {
                t = t.coerceIn(((from - along[i]) / segLen).coerceAtLeast(0.0), ((to - along[i]) / segLen).coerceAtMost(1.0))
            }
            t = t.coerceIn(0.0, 1.0)
            val d = hypot(x[i] + t * dx - px, y[i] + t * dy - py)
            if (best == null || d < best.off) best = Hit(along[i] + t * segLen, d)
        }
        return best
    }

    /** 路程 [d] 处的点 */
    fun pointAt(d: Double): LatLon {
        if (pts.size < 2) return pts.firstOrNull() ?: LatLon(0.0, 0.0)
        val dd = d.coerceIn(0.0, length)
        var lo = 0; var hi = pts.size - 1
        while (hi - lo > 1) { val m = (lo + hi) / 2; if (along[m] <= dd) lo = m else hi = m }
        val seg = along[hi] - along[lo]
        val t = if (seg > 0) (dd - along[lo]) / seg else 0.0
        return LatLon(pts[lo].lat + (pts[hi].lat - pts[lo].lat) * t, pts[lo].lon + (pts[hi].lon - pts[lo].lon) * t)
    }

    /** 点 [p] 到这条线（整条）的最近距离，米；用外包框先粗筛，[within] 以外的段不细算 */
    fun distance(p: LatLon, within: Double): Double {
        val (px, py) = xy(p)
        var best = Double.MAX_VALUE
        for (i in 0 until pts.size - 1) {
            if (minOf(x[i], x[i + 1]) - within > px || maxOf(x[i], x[i + 1]) + within < px ||
                minOf(y[i], y[i + 1]) - within > py || maxOf(y[i], y[i + 1]) + within < py) continue
            val dx = x[i + 1] - x[i]; val dy = y[i + 1] - y[i]
            val l2 = dx * dx + dy * dy
            val t = if (l2 > 0) (((px - x[i]) * dx + (py - y[i]) * dy) / l2).coerceIn(0.0, 1.0) else 0.0
            val d = hypot(x[i] + t * dx - px, y[i] + t * dy - py)
            if (d < best) best = d
        }
        return best
    }

    companion object {
        const val KY = 110_574.0

        /** 去掉和前一个点几乎重合的点 */
        fun dedup(pts: List<LatLon>): List<LatLon> {
            val out = ArrayList<LatLon>(pts.size)
            for (p in pts) { val q = out.lastOrNull(); if (q == null || abs(q.lat - p.lat) > 1e-7 || abs(q.lon - p.lon) > 1e-7) out += p }
            return out
        }
    }
}
