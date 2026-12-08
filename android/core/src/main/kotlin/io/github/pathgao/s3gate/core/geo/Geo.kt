package io.github.pathgao.s3gate.core.geo

import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.roundToInt
import kotlin.math.roundToLong
import kotlin.math.sin
import kotlin.math.sqrt

/**
 * WGS-84 → GCJ-02（国内图商坐标）。MotoNav 协议 2.4 的 `#p` 平面坐标按 GCJ-02 算（原版 App 用高德定位）。
 * 公开的偏移公式；国外不偏移。记录和导出仍存 WGS-84（FIT/GPX 要的就是它）。
 */
object Gcj02 {
    private const val A = 6378245.0
    private const val EE = 0.00669342162296594323

    fun outOfChina(lat: Double, lon: Double) = lon < 72.004 || lon > 137.8347 || lat < 0.8293 || lat > 55.8271

    /** 返回 (lat, lon) */
    fun fromWgs(lat: Double, lon: Double): Pair<Double, Double> {
        if (outOfChina(lat, lon)) return lat to lon
        var dLat = tLat(lon - 105.0, lat - 35.0)
        var dLon = tLon(lon - 105.0, lat - 35.0)
        val radLat = lat / 180.0 * PI
        var magic = sin(radLat)
        magic = 1 - EE * magic * magic
        val sq = sqrt(magic)
        dLat = (dLat * 180.0) / ((A * (1 - EE)) / (magic * sq) * PI)
        dLon = (dLon * 180.0) / (A / sq * cos(radLat) * PI)
        return (lat + dLat) to (lon + dLon)
    }

    private fun tLat(x: Double, y: Double): Double {
        var r = -100.0 + 2.0 * x + 3.0 * y + 0.2 * y * y + 0.1 * x * y + 0.2 * sqrt(abs(x))
        r += (20.0 * sin(6.0 * x * PI) + 20.0 * sin(2.0 * x * PI)) * 2.0 / 3.0
        r += (20.0 * sin(y * PI) + 40.0 * sin(y / 3.0 * PI)) * 2.0 / 3.0
        r += (160.0 * sin(y / 12.0 * PI) + 320 * sin(y * PI / 30.0)) * 2.0 / 3.0
        return r
    }

    private fun tLon(x: Double, y: Double): Double {
        var r = 300.0 + x + 2.0 * y + 0.1 * x * x + 0.1 * x * y + 0.1 * sqrt(abs(x))
        r += (20.0 * sin(6.0 * x * PI) + 20.0 * sin(2.0 * x * PI)) * 2.0 / 3.0
        r += (20.0 * sin(x * PI) + 40.0 * sin(x / 3.0 * PI)) * 2.0 / 3.0
        r += (150.0 * sin(x / 12.0 * PI) + 300.0 * sin(x / 30.0 * PI)) * 2.0 / 3.0
        return r
    }
}

/**
 * MotoNav 协议 2.4 的位置坐标系：第一次定位时按 0.1° 网格取原点，进程内不变。
 * id = ((round(la*10)*7919 + round(lo*10)*104729) & 0x7FFF) | 1；x 向东、y 向北，单位分米。输入 GCJ-02
 */
class PosFrame(lat: Double, lon: Double) {
    val refLat = (lat * 10).roundToInt() / 10.0
    val refLon = (lon * 10).roundToInt() / 10.0
    val id = (((refLat * 10).roundToInt() * 7919 + (refLon * 10).roundToInt() * 104729) and 0x7FFF) or 1
    private val k = cos(refLat / 180.0 * PI) * 111320.0

    /** (x 分米, y 分米) */
    fun project(lat: Double, lon: Double): Pair<Long, Long> =
        ((lon - refLon) * k * 10).roundToLong() to ((lat - refLat) * 110574.0 * 10).roundToLong()
}

/** 两点大圆距离，米 */
fun haversineM(lat1: Double, lon1: Double, lat2: Double, lon2: Double): Double {
    val r = 6371008.8
    val p1 = lat1 / 180 * PI; val p2 = lat2 / 180 * PI
    val dp = p2 - p1; val dl = (lon2 - lon1) / 180 * PI
    val a = sin(dp / 2) * sin(dp / 2) + cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2)
    return 2 * r * atan2(sqrt(a), sqrt(1 - a))
}

/** 从点 1 到点 2 的方位角，度，正北 0 顺时针 */
fun bearingDeg(lat1: Double, lon1: Double, lat2: Double, lon2: Double): Double {
    val p1 = lat1 / 180 * PI; val p2 = lat2 / 180 * PI; val dl = (lon2 - lon1) / 180 * PI
    val y = sin(dl) * cos(p2); val x = cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl)
    return (atan2(y, x) * 180 / PI + 360) % 360
}
