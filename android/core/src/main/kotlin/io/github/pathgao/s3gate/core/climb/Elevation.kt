package io.github.pathgao.s3gate.core.climb

import kotlin.math.pow

/** 标准大气：气压 hPa → 海拔 m（和 OpenRide fusion_baro_alt_m 相同的公式） */
fun baroAltM(hPa: Double): Double = 44330.0 * (1.0 - (hPa / 1013.25).pow(1.0 / 5.255))

/**
 * 实时高程融合（docs/free-climb.md 4.2）。
 *
 * 有气压计：h = hb + off，hb 是气压海拔（最近 5 个读数取中值去尖刺），off 有 GPS 时慢慢学：off += 0.02 × (h_gps − hb − off)。
 * 第一次有 GPS 时 off 直接取差值。短时变化全来自气压计，长期由 GPS 拉住。
 * 没有气压计（或 5 秒没读数）：h = GPS 海拔过 30 秒中值，再指数平滑。
 */
class AltFusion {
    private val baro = ArrayDeque<Double>()
    private var baroAt: Long? = null
    private var off: Double? = null
    private val gps = ArrayDeque<Pair<Long, Double>>()
    private var gpsSmooth: Double? = null
    private var gpsAt: Long? = null

    fun onPressure(tMs: Long, hPa: Double) {
        if (hPa !in 300.0..1100.0) return
        baro.addLast(baroAltM(hPa)); if (baro.size > 5) baro.removeFirst()
        baroAt = tMs
    }

    /** GPS 海拔（最好是海拔而不是椭球高）；水平精度差于 [MAX_ACC_M] 的不用 */
    fun onGps(tMs: Long, altM: Double, accM: Double?) {
        if (accM != null && accM > MAX_ACC_M) return
        gpsAt = tMs
        val hb = hb(tMs)
        if (hb != null) off = off?.let { it + OFF_GAIN * (altM - hb - it) } ?: (altM - hb)
        gps.addLast(tMs to altM)
        while (gps.isNotEmpty() && tMs - gps.first().first > MEDIAN_MS) gps.removeFirst()
        val med = gps.map { it.second }.sorted().let { it[it.size / 2] }
        gpsSmooth = gpsSmooth?.let { it + EMA * (med - it) } ?: med
    }

    fun hasBaro(tMs: Long) = hb(tMs) != null

    /** 融合海拔（绝对值）：有气压计但还没 GPS 校过零点时是 null */
    fun altM(tMs: Long): Double? {
        val hb = hb(tMs)
        if (hb != null) return off?.let { hb + it }
        return if (gpsFresh(tMs)) gpsSmooth else null
    }

    /**
     * 算坡度和爬升用的海拔：有气压计时只用气压海拔 hb（零点 off 的慢变化不是地形，混进来会造假坡），否则同 [altM]
     */
    fun relAltM(tMs: Long): Double? = hb(tMs) ?: altM(tMs)

    /** 2 = 气压计，1 = 只有 GPS，0 = 没有 */
    fun quality(tMs: Long) = when { hb(tMs) != null -> 2; gpsFresh(tMs) && gpsSmooth != null -> 1; else -> 0 }

    private fun gpsFresh(tMs: Long) = gpsAt?.let { tMs - it <= STALE_MS } == true

    private fun hb(tMs: Long): Double? {
        val at = baroAt ?: return null
        return if (baro.isEmpty() || tMs - at > STALE_MS) null else baro.sorted()[baro.size / 2]
    }

    companion object {
        const val OFF_GAIN = 0.02
        const val MEDIAN_MS = 30_000L
        const val EMA = 0.2
        const val STALE_MS = 5_000L
        const val MAX_ACC_M = 50.0
    }
}

/**
 * 当前坡度（docs/free-climb.md 4.3）：按骑行距离每 10 m 采一个 (d, h)，存最近 300 m；
 * 窗口内最小二乘直线的斜率 × 100 = 坡度 %。有气压计窗口 60 m，只有 GPS 300 m。
 * 速度 < 3 km/h 冻结（显示停车前的值）；夹到 ±25 %。窗口里的点跨度不到窗口的 80 % 时还没有坡度。
 * 换色的 0.5 % 迟滞在仪表上做（ride_state 收的是 0.1 % 的值）。
 */
class GradePipeline {
    private val pts = ArrayDeque<Pair<Double, Double>>()
    private var baro: Boolean? = null
    /** 最近一次算出的坡度 %，冻结时保持 */
    var pct: Double? = null; private set
    var quality = 0; private set

    /** [distM] 单调增的骑行距离；倒退（清零）时重来。返回当前坡度 */
    fun update(distM: Double, altM: Double, kmh: Double, hasBaro: Boolean): Double? {
        if (baro != hasBaro) { pts.clear(); pct = null; baro = hasBaro }
        if (pts.isNotEmpty() && distM < pts.last().first) { pts.clear(); pct = null }
        if (kmh < FREEZE_KMH) return pct
        if (pts.isEmpty() || distM - pts.last().first >= STEP_M) pts.addLast(distM to altM)
        while (pts.isNotEmpty() && pts.first().first < distM - KEEP_M) pts.removeFirst()
        val w = if (hasBaro) WIN_BARO_M else WIN_GPS_M
        val last = pts.last().first
        val win = pts.filter { it.first >= last - w }
        if (win.size < 3 || last - win.first().first < w * 0.8) { pct = null; quality = 0; return null }
        val n = win.size
        val md = win.sumOf { it.first } / n; val mh = win.sumOf { it.second } / n
        var sxy = 0.0; var sxx = 0.0
        win.forEach { (d, h) -> sxy += (d - md) * (h - mh); sxx += (d - md) * (d - md) }
        pct = (sxy / sxx * 100.0).coerceIn(-MAX_PCT, MAX_PCT)
        quality = if (hasBaro) 2 else 1
        return pct
    }

    fun reset() { pts.clear(); pct = null; quality = 0 }

    companion object {
        const val STEP_M = 10.0
        const val KEEP_M = 300.0
        const val WIN_BARO_M = 60.0
        const val WIN_GPS_M = 300.0
        const val FREEZE_KMH = 3.0
        const val MAX_PCT = 25.0
    }
}

/**
 * 累计爬升：海拔再过一道指数平滑（约 10 秒），上升超过迟滞才计入，下降超过迟滞把参考点放低。
 * 迟滞：有气压计 2 m（free-climb 4.7）；只有 GPS 5 m（GPS 海拔抖动大，同 BRouter 的默认值，free-climb 1.3）。
 * 停车时（< 3 km/h）参考点跟着走、不计（停着时气压随天气变不算爬升）。
 */
class Ascent {
    var totalM = 0.0; private set
    private var ema: Double? = null
    private var ref: Double? = null

    fun update(altM: Double, kmh: Double, baro: Boolean = true) {
        val hystM = if (baro) HYST_BARO_M else HYST_GPS_M
        val e = ema?.let { it + 0.1 * (altM - it) } ?: altM
        ema = e
        val r = ref
        when {
            r == null || kmh < GradePipeline.FREEZE_KMH -> ref = e
            e - r >= hystM -> { totalM += e - r; ref = e }
            r - e >= hystM -> ref = e
        }
    }

    /** 开始记录时清零（#SR,1） */
    fun reset() { totalM = 0.0; ref = ema }

    companion object {
        const val HYST_BARO_M = 2.0
        const val HYST_GPS_M = 5.0
    }
}
