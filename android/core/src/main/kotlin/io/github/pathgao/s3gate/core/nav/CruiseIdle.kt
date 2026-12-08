package io.github.pathgao.s3gate.core.nav

import io.github.pathgao.s3gate.core.geo.haversineM

/**
 * 巡航自动退出（G6）：连续 [idleMs]（默认 10 分钟）没离开过一个 [moveM] 米的圈就该退出。
 * 用位移不用车速：GPS 停着时车速会在 0–2 km/h 抖，位移圈不受影响。一直没有定位也算没动（没定位巡航本来就没数据）。
 * 纯逻辑，时间由调用方给（手机单调时钟毫秒）
 */
class CruiseIdle(private val idleMs: Long = 10 * 60_000L, private val moveM: Double = 50.0) {
    private var anchor: LatLon? = null
    private var since = -1L

    val running get() = since >= 0

    fun start(t: Long) { anchor = null; since = t }
    fun stop() { anchor = null; since = -1 }

    /** 一次定位 */
    fun pos(t: Long, p: LatLon) {
        if (!running) return
        val a = anchor
        if (a == null || haversineM(a.lat, a.lon, p.lat, p.lon) > moveM) { anchor = p; since = t }
    }

    fun shouldStop(t: Long) = running && t - since >= idleMs
}
