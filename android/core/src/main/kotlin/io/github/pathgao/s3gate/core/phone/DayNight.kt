package io.github.pathgao.s3gate.core.phone

import kotlin.math.acos
import kotlin.math.asin
import kotlin.math.cos
import kotlin.math.floor
import kotlin.math.sin

/**
 * 日夜（设计文档 C13、协议 2.5 `#n`）：按位置和日期算日出日落，白天 0、夜里 1，变了才发 `#n`。
 * OpenRide 的 DayNight.kt 只是跟码表配色走、不算日出日落，这里另写（NOAA 简化算法，误差 1–2 分钟，够用）。
 */
object SunTimes {
    /**
     * [utcMs] 所在的当地太阳日（按经度）的日出、日落，UTC 毫秒。太阳仰角 -0.833°（含大气折射和日面半径）。
     * 极昼返回 (null, null) 且 [polarDay] 为真；极夜返回 (null, null)
     */
    data class Result(val riseUtcMs: Long?, val setUtcMs: Long?, val polarDay: Boolean)

    fun of(utcMs: Long, lat: Double, lon: Double): Result {
        val day = floor(utcMs / 86_400_000.0 + lon / 360.0)   // 按当地太阳日取「这一天」（1970-01-01 起），东八区早上 7 点算当天
        val jd = day + 2440588.0                        // 当天正午 UTC 的儒略日（算法按正午起算的日数）
        val n = jd - 2451545.0 + 0.0008
        val jStar = n - lon / 360.0
        val m = (357.5291 + 0.98560028 * jStar) % 360.0
        val mr = Math.toRadians(m)
        val c = 1.9148 * sin(mr) + 0.02 * sin(2 * mr) + 0.0003 * sin(3 * mr)
        val lambda = Math.toRadians((m + c + 180 + 102.9372) % 360.0)
        val jTransit = 2451545.0 + jStar + 0.0053 * sin(mr) - 0.0069 * sin(2 * lambda)
        val decl = asin(sin(lambda) * sin(Math.toRadians(23.4397)))
        val phi = Math.toRadians(lat)
        val cosW = (sin(Math.toRadians(-0.833)) - sin(phi) * sin(decl)) / (cos(phi) * cos(decl))
        if (cosW < -1) return Result(null, null, true)
        if (cosW > 1) return Result(null, null, false)
        val w = Math.toDegrees(acos(cosW))
        fun ms(j: Double) = ((j - 2440587.5) * 86_400_000.0).toLong()
        return Result(ms(jTransit - w / 360.0), ms(jTransit + w / 360.0), false)
    }

    /** 此刻是不是夜里 */
    fun isNight(utcMs: Long, lat: Double, lon: Double): Boolean {
        val r = of(utcMs, lat, lon)
        if (r.riseUtcMs == null || r.setUtcMs == null) return !r.polarDay
        // 当天（按经度的太阳日）的日出日落；如果此刻在今天日出之前或日落之后就是夜
        return utcMs < r.riseUtcMs || utcMs > r.setUtcMs
    }

}

/** `#n` 去重：值变了才给一条消息（协议 2.5「每分钟算一次，变了才发」） */
class NightFeed {
    var night: Boolean? = null; private set
    fun update(isNight: Boolean): String? = if (isNight == night) null else { night = isNight; io.github.pathgao.s3gate.core.gate.proto.MotoNav.night(isNight) }
    /** 重连补发 */
    fun resend(): String? = night?.let { io.github.pathgao.s3gate.core.gate.proto.MotoNav.night(it) }
}
