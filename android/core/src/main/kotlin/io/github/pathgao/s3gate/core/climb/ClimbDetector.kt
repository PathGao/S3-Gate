package io.github.pathgao.s3gate.core.climb

import io.github.pathgao.s3gate.core.geo.haversineM
import kotlin.math.max

/** 识别用的一个采样点：骑行距离 m、高程 m（只用气压海拔或只有 GPS 时的平滑海拔）、位置（判掉头用，可空） */
data class ClimbPt(val d: Double, val h: Double, val lat: Double? = null, val lon: Double? = null)

/** 状态机的四个状态（docs/free-climb.md 4.4）。[code] 是 `#CS` 的状态：IDLE、CANDIDATE 不发 */
enum class ClimbPhase(val code: Int) { IDLE(0), CANDIDATE(0), CLIMBING(2), SUMMIT(3) }

/** 一段坡现在的读数（App 界面、track.csv 用） */
data class ClimbSnap(
    val phase: ClimbPhase,
    /** 本次骑行第几个坡（1 起），没在坡上是 0 */
    val idx: Int,
    /** 坡上已骑 m、已爬升 m（最高点 − 起点）、均坡 %（已爬部分） */
    val doneM: Double, val ascM: Double, val avgPct: Double,
)

/**
 * 识别「已经在爬」（docs/free-climb.md 4.4，爬坡一期）：只看已骑过的高程。
 *
 * ```
 * IDLE ──(近窗坡度 ≥ 3% 持续 50 m)──► CANDIDATE   起点 = 回溯到最近的谷底，再把坡脚的平路修掉（4.6 第 4 步）
 * CANDIDATE ──(从起点 均坡 < 2%)──► IDLE
 * CANDIDATE ──(长度 ≥ 300 m 且 均坡 ≥ 3% 且 长度 × 均坡 ≥ 阈值)──► CLIMBING     本次骑行的坡号 +1
 * CLIMBING ──(从最高点下降 ≥ max(10 m, 已爬升 × 20%)，或过最高点 300 m 没有新高)──► SUMMIT   坡终点 = 最高点
 * SUMMIT ──(10 秒)──► IDLE
 * CLIMBING ──(掉头：沿来路往回骑，或停车超过 20 分钟)──► IDLE   作废，不显示登顶
 * ```
 *
 * 近窗：有气压计 100 m（4.4 的 g_100），只有 GPS 300 m（GPS 海拔噪声大，同 4.3 的坡度窗口）。
 * 速度 < 3 km/h 状态机暂停（E7）。距离倒退（清零）时全部重来。阈值三档 1500 / 3500 / 8000，默认 3500（Q3）。
 */
class ClimbDetector(var threshold: Int = DEFAULT_THRESHOLD) {
    private val pts = ArrayDeque<ClimbPt>()
    var phase = ClimbPhase.IDLE; private set
    /** 本次骑行已经确认的坡数 */
    var count = 0; private set
    /** 当前（或刚登顶的）坡的起点、最高点 */
    var start: ClimbPt? = null; private set
    var top: ClimbPt? = null; private set
    private var aboveFrom: Double? = null
    private var summitAt = 0L
    private var stoppedAt: Long? = null
    private var baro = true

    /** 坡上的采样点（起点到现在），给剖面用 */
    fun climbPoints(): List<ClimbPt> { val s = start ?: return emptyList(); return pts.filter { it.d >= s.d } }

    fun snap(): ClimbSnap {
        val s = start; val t = top; val last = pts.lastOrNull()
        if (s == null || t == null || last == null || (phase != ClimbPhase.CLIMBING && phase != ClimbPhase.SUMMIT)) return ClimbSnap(phase, 0, 0.0, 0.0, 0.0)
        val end = if (phase == ClimbPhase.SUMMIT) t else last
        val len = end.d - s.d
        return ClimbSnap(phase, count, len, t.h - s.h, if (len > 0) (end.h - s.h) / len * 100 else 0.0)
    }

    /** 骑行中途重来（新记录、换模式）：坡号也清零 */
    fun reset() { pts.clear(); clear(); count = 0 }

    private fun clear() { phase = ClimbPhase.IDLE; start = null; top = null; aboveFrom = null; stoppedAt = null }

    /**
     * 每次定位调一次。[distM] 单调增的骑行距离，[altM] 高程，[hasBaro] 有没有气压计。
     * 返回这一步状态有没有变：变成的状态，或 [Change.CLEARED]（作废）
     */
    fun update(tMs: Long, distM: Double, altM: Double, kmh: Double, hasBaro: Boolean, lat: Double? = null, lon: Double? = null): Change? {
        lastT = tMs
        if (baro != hasBaro) { baro = hasBaro; if (phase == ClimbPhase.IDLE || phase == ClimbPhase.CANDIDATE) { pts.clear(); clear() } }
        if (pts.isNotEmpty() && distM < pts.last().d - 1) {
            val was = phase
            pts.clear(); clear()
            return if (was == ClimbPhase.CLIMBING || was == ClimbPhase.SUMMIT) Change.CLEARED else null
        }
        if (phase == ClimbPhase.SUMMIT && tMs - summitAt >= SUMMIT_MS) { clear(); trim(); return Change.ENDED }
        // E7：停车暂停；停太久结束本坡
        if (kmh < GradePipeline.FREEZE_KMH) {
            val at = stoppedAt ?: tMs.also { stoppedAt = it }
            if (phase == ClimbPhase.CLIMBING && tMs - at >= STOP_END_MS) { clear(); trim(); return Change.CLEARED }
            return null
        }
        stoppedAt = null
        if (pts.isNotEmpty() && distM - pts.last().d < STEP_M) return null
        val p = ClimbPt(distM, altM, lat, lon)
        pts.addLast(p)
        trim()

        return when (phase) {
            ClimbPhase.IDLE -> {
                val g = nearGrade()
                if (g == null || g < ENTER_PCT) { aboveFrom = null; null }
                else {
                    val from = aboveFrom ?: p.d.also { aboveFrom = it }
                    if (p.d - from >= ENTER_RUN_M) { start = valley(); top = start; phase = ClimbPhase.CANDIDATE; candidate(p) ?: Change.CANDIDATE }
                    else null
                }
            }
            ClimbPhase.CANDIDATE -> candidate(p)
            ClimbPhase.CLIMBING -> climbing(p)
            ClimbPhase.SUMMIT -> null
        }
    }

    enum class Change { CANDIDATE, STARTED, SUMMIT, ENDED, CLEARED, DROPPED }

    private fun candidate(p: ClimbPt): Change? {
        val s = start!!
        if (p.h > top!!.h + topEps()) top = p
        val len = p.d - s.d
        if (len <= 0) return null
        val avg = (p.h - s.h) / len * 100
        if (len >= DROP_MIN_M && avg < DROP_PCT) { clear(); return Change.DROPPED }
        if (len >= MIN_LEN_M && avg >= ENTER_PCT && len * avg >= threshold) {
            phase = ClimbPhase.CLIMBING
            count++
            top = pts.filter { it.d >= s.d }.fold(s) { t, q -> if (q.h > t.h + topEps()) q else t }
            return Change.STARTED
        }
        return null
    }

    private fun climbing(p: ClimbPt): Change? {
        val s = start!!
        if (p.h > top!!.h + topEps()) top = p
        val t = top!!
        if (retracing()) { clear(); trim(); return Change.CLEARED }
        val asc = t.h - s.h
        if (t.h - p.h >= max(END_DROP_M, asc * END_DROP_FRAC) || p.d - t.d >= END_FLAT_M) {
            phase = ClimbPhase.SUMMIT
            summitAt = lastT
            return Change.SUMMIT
        }
        return null
    }

    private var lastT = 0L

    /** 近窗坡度：最近 [nearWindow] 米的最小二乘斜率 %；点跨度不到窗口 80 % 时是 null */
    private fun nearGrade(): Double? {
        val last = pts.last().d
        val w = if (baro) NEAR_BARO_M else NEAR_GPS_M
        val win = pts.filter { it.d >= last - w }
        if (win.size < 3 || last - win.first().d < w * 0.8) return null
        return slope(win)
    }

    /**
     * 从现在往回找最近的谷底（往回走高度升过 [VALLEY_HYST_M] 就停），再把坡脚的平路修掉：起点往前挪，直到起点后 50 m 的
     * 拟合坡度 ≥ 3%。4.6 第 4 步写的是后 100 m 均坡 ≥ 2%，那样 6% 的坡起点会落在坡脚前 60 m 左右，坡长多算；这样只差 20 m 左右
     */
    private fun valley(): ClimbPt {
        val l = pts.toList()
        var mi = l.size - 1
        for (i in l.size - 1 downTo 0) {
            if (l[i].h < l[mi].h) mi = i
            if (l[i].h > l[mi].h + VALLEY_HYST_M) break
        }
        var s = mi
        while (s < l.size - 1) {
            val ahead = l.subList(s, l.size).filter { it.d <= l[s].d + TRIM_M }
            if (ahead.size >= 3 && ahead.last().d - l[s].d >= TRIM_M * 0.8 && slope(ahead) < ENTER_PCT) s++ else break
        }
        return l[s]
    }

    /**
     * 掉头（E6）：坡上已经低于最高点 3 m，最近 3 个点都落在坡上来路（往回 60 m 以前的点）15 m 以内。
     * 盘山路的之字弯两条腿一般相距 15 m 以上，且之字弯是一直往上爬的，不会低于最高点。
     */
    private fun retracing(): Boolean {
        val s = start ?: return false
        if (pts.size < 3 || top!!.h - pts.last().h < 3) return false
        val path = pts.filter { it.d >= s.d && it.lat != null && it.lon != null }
        return pts.takeLast(3).all { q ->
            q.lat != null && q.lon != null && path.any { it.d <= q.d - 60 && haversineM(it.lat!!, it.lon!!, q.lat, q.lon) <= 15 }
        }
    }

    /** 新的最高点要比旧的高出这么多才算（平顶上海拔噪声会把「最高点」一路往前带，坡长就多算了） */
    private fun topEps() = if (baro) TOP_EPS_BARO_M else TOP_EPS_GPS_M

    /** 不在坡上时只留最近 [KEEP_IDLE_M]（找谷底够用）；坡上从起点留起 */
    private fun trim() {
        val s = start
        val last = pts.lastOrNull()?.d ?: return
        val keepFrom = if (s != null) minOf(s.d, last - KEEP_IDLE_M) else last - KEEP_IDLE_M
        while (pts.isNotEmpty() && pts.first().d < keepFrom) pts.removeFirst()
    }

    companion object {
        const val DEFAULT_THRESHOLD = 3500
        val THRESHOLDS = listOf(1500, 3500, 8000)
        const val STEP_M = 10.0
        const val NEAR_BARO_M = 100.0
        const val NEAR_GPS_M = 300.0
        const val ENTER_PCT = 3.0
        const val ENTER_RUN_M = 50.0
        const val DROP_PCT = 2.0
        const val DROP_MIN_M = 100.0
        const val MIN_LEN_M = 300.0
        const val END_DROP_M = 10.0
        const val END_DROP_FRAC = 0.2
        const val END_FLAT_M = 300.0
        const val SUMMIT_MS = 10_000L
        const val STOP_END_MS = 20 * 60_000L
        const val VALLEY_HYST_M = 3.0
        const val TRIM_M = 50.0
        const val TOP_EPS_BARO_M = 0.5
        const val TOP_EPS_GPS_M = 1.5
        const val KEEP_IDLE_M = 1500.0

        fun slope(win: List<ClimbPt>): Double {
            val n = win.size
            val md = win.sumOf { it.d } / n; val mh = win.sumOf { it.h } / n
            var sxy = 0.0; var sxx = 0.0
            win.forEach { sxy += (it.d - md) * (it.h - mh); sxx += (it.d - md) * (it.d - md) }
            return if (sxx > 0) sxy / sxx * 100 else 0.0
        }
    }
}
