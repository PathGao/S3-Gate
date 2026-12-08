package io.github.pathgao.s3gate.core.feed

import io.github.pathgao.s3gate.core.climb.AltFusion
import io.github.pathgao.s3gate.core.climb.Ascent
import io.github.pathgao.s3gate.core.climb.ClimbFeed
import io.github.pathgao.s3gate.core.climb.ClimbSnap
import io.github.pathgao.s3gate.core.climb.GradePipeline
import io.github.pathgao.s3gate.core.gate.proto.GateCodec
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.geo.PosFrame
import io.github.pathgao.s3gate.core.geo.bearingDeg
import io.github.pathgao.s3gate.core.geo.haversineM
import kotlin.math.roundToInt

/** 一次手机定位（WGS-84）。[tMs] 手机单调时钟，[utcMs] 定位时刻的 UTC。无值的项是 null */
data class Fix(
    val tMs: Long, val utcMs: Long, val lat: Double, val lon: Double,
    /** 海拔 m（有 MSL 用 MSL，否则椭球高） */
    val altM: Double?,
    val kmh: Double?, val bearing: Double?, val accM: Double?, val sats: Int?,
)

/** 这一秒手机算出来的量，给记录用 */
data class FeedSnap(
    val fix: Fix?,
    /** 融合海拔 m */
    val altM: Double?,
    /** 坡度 %，质量 1 粗略 2 好 */
    val gradePct: Double?, val gradeQ: Int,
    /** 累计爬升 m（从上次 [PhoneFeed.resetAscent] 起） */
    val ascM: Int,
    /** 手机自己积的距离 m（GPS，或有轮速时轮速） */
    val distM: Double,
    /** 爬坡识别（只自行车模式）；没在坡上时 phase 是 IDLE/CANDIDATE */
    val climb: ClimbSnap? = null,
)

/**
 * 手机数据推送（设计文档 C8、BK1、BK4，6.3 节）：每次定位产出要发给仪表的消息。
 *
 * - `#v` 三模式都发，值变才发
 * - `#p` 三模式都发，每次定位都发；车速 < 4 km/h 沿用上次朝向。平面坐标按 WGS-84 算（协议 2.15 开头 B5「仪表内部一律 WGS-84」）：
 *   底图、路线、电子眼、全彩帧锚点都是 WGS-84，`#p` 以前按 GCJ-02 算，国内和它们差几百米，仪表判「车开出全彩帧」、底图错位（S2）
 * - `#SG` 海拔、卫星、精度、累计爬升：值变就发，不变也每 3 秒发一次（仪表 5 秒没收到就当过期，显示「--」）
 * - `#CG` 只在自行车模式：有坡度 1 Hz 发；坡度没了发一次 `#CG,0,0`
 * - `#CS #CP #CC` 只在自行车模式：爬坡一期的识别和坡上读数（[ClimbFeed]），和坡度用同一个海拔、同一个距离
 *
 * 坡度和爬升用的距离：5 秒内收到过轮速累计（`D,`）就用轮速的增量，否则用 GPS 两点距离（精度差于 25 m 的不积）。
 */
class PhoneFeed {
    private val fusion = AltFusion()
    private val grade = GradePipeline()
    private val ascent = Ascent()
    private var frame: PosFrame? = null
    /** `#p` 的坐标系（第一次定位时定），导航的电子眼、地图图片要用同一个 */
    val posFrame: PosFrame? get() = frame
    private var heading = 0
    private var lastFix: Fix? = null
    private var distM = 0.0
    private var wheel: Int? = null
    private var wheelAt: Long? = null
    private var wheelPending = 0.0
    private var sentV: Int? = null
    private var sentSg: String? = null
    private var sentSgAt: Long? = null
    private var gradeOn = false
    val climb = ClimbFeed()

    var snap = FeedSnap(null, null, null, 0, 0, 0.0); private set

    fun onPressure(tMs: Long, hPa: Double) = fusion.onPressure(tMs, hPa)

    /** 仪表 `D,` 轮速累计米 */
    fun onWheel(tMs: Long, meters: Int) {
        val w = wheel
        val at = wheelAt
        if (w != null && at != null && meters >= w && tMs - at <= WHEEL_FRESH_MS) wheelPending += meters - w
        wheel = meters; wheelAt = tMs
    }

    /** 开始记录（#SR,1）：累计爬升清零 */
    fun resetAscent() { ascent.reset(); snap = snap.copy(ascM = 0) }

    /** 开始记录：坡号从 1 重新数（正在坡上的那段收掉，发 #CC） */
    fun resetClimbs(): List<String> = climb.reset()

    /** 连接断开后重发：下次的 #v、#SG 不去重 */
    fun resend() { sentV = null; sentSg = null; gradeOn = false }

    /** 定位没带速度、方向（模拟器 geo fix、部分机型）时，用和上一次定位的距离、方位补上 */
    private fun fill(raw: Fix): Fix {
        val p = lastFix ?: return raw
        val dt = raw.tMs - p.tMs
        if (dt !in 500..5_000) return raw
        val d = haversineM(p.lat, p.lon, raw.lat, raw.lon)
        return raw.copy(kmh = raw.kmh ?: (d / dt * 3600.0), bearing = raw.bearing ?: bearingDeg(p.lat, p.lon, raw.lat, raw.lon).takeIf { d > 1 })
    }

    fun onFix(raw: Fix, mode: Mode?): List<String> {
        val f = fill(raw)
        val out = mutableListOf<String>()
        f.altM?.let { fusion.onGps(f.tMs, it, f.accM) }
        val kmh = f.kmh ?: 0.0

        // 距离：轮速优先
        val prev = lastFix
        val wheelFresh = wheelAt?.let { f.tMs - it <= WHEEL_FRESH_MS } == true
        val step = when {
            wheelFresh -> wheelPending
            prev != null && (f.accM ?: 0.0) <= 25.0 -> haversineM(prev.lat, prev.lon, f.lat, f.lon).takeIf { kmh >= 1.0 } ?: 0.0
            else -> 0.0
        }
        wheelPending = 0.0
        distM += step
        lastFix = f

        val rel = fusion.relAltM(f.tMs)
        val g = rel?.let { grade.update(distM, it, kmh, fusion.hasBaro(f.tMs)) }
        rel?.let { ascent.update(it, kmh, fusion.hasBaro(f.tMs)) }
        val alt = fusion.altM(f.tMs)
        val cl = climb.onSample(f.tMs, distM, rel, kmh, fusion.hasBaro(f.tMs), f.lat, f.lon, mode == Mode.BIKE)
        snap = FeedSnap(f, alt, g, if (g != null) grade.quality else 0, ascent.totalM.toInt(), distM,
            if (mode == Mode.BIKE) climb.detector.snap() else null)

        // #v
        val v = kmh.roundToInt().coerceAtLeast(0)
        if (f.kmh != null && v != sentV) { out += GateCodec.speed(v); sentV = v }
        // #p
        val fr = frame ?: PosFrame(f.lat, f.lon).also { frame = it }
        if (kmh >= 4.0 && f.bearing != null) heading = (f.bearing.roundToInt() % 360 + 360) % 360
        val (x, y) = fr.project(f.lat, f.lon)
        out += GateCodec.position(fr.id, x, y, heading, v)
        // #SG
        val sg = GateCodec.gps(alt?.let { (it * 10).roundToInt() }, f.sats, null, f.accM?.roundToInt(), ascent.totalM.toInt())
        if (sg != sentSg || sentSgAt.let { it == null || f.tMs - it >= SG_KEEPALIVE_MS }) { out += sg; sentSg = sg; sentSgAt = f.tMs }
        // #CG
        if (mode == Mode.BIKE) {
            if (g != null) { out += GateCodec.grade((g * 10).roundToInt().coerceIn(-250, 250), grade.quality); gradeOn = true }
            else if (gradeOn) { out += GateCodec.grade(0, 0); gradeOn = false }
        } else gradeOn = false
        out += cl
        return out
    }

    companion object {
        const val WHEEL_FRESH_MS = 5_000L
        const val SG_KEEPALIVE_MS = 3_000L
    }
}
