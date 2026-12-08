package io.github.pathgao.s3gate.core.phone

import io.github.pathgao.s3gate.core.gate.proto.MotoNav

/**
 * 天气（设计文档 C9、5.3，协议 2.9）：和风天气 v7 接口的 JSON → 仪表消息。
 * 接口：`/v7/weather/now`、`/v7/weather/24h`、`/v7/minutely/5m`、`/v7/warning/now`、`/v7/air/now`（或 `/airquality/v1/current`），
 * 地名来自 `/geo/v2/city/lookup`。拉数据在 :app 的 WeatherFeed，这里只做映射，单测用录下来的 JSON。
 *
 * 发送顺序照协议：先图片栏 3 地名·天气、4 风·湿度、7 降雨描述、8 空气、9–11 预警，再 `#WX`，最后 `#W`。
 */
data class WeatherOut(val images: Map<Int, String?>, val extra: String, val main: String)

object WeatherMap {
    /** 和风图标代码（https://dev.qweather.com/docs/resource/icons/）→ 协议的 0–11 */
    fun icon(code: Int?): Int = when (code) {
        null -> 2
        100, 900 -> 0
        150 -> 10
        101, 102, 103 -> 1
        151, 152, 153 -> 11
        104, 901 -> 2
        in 302..304 -> 5
        in 307..312, in 316..318 -> 4
        in 300..399 -> 3
        404, 405, 406, 456 -> 8
        in 400..499 -> 6
        in 503..508 -> 9
        in 500..515 -> 7
        else -> 2
    }

    /** 预警级别：和风 severity（新版 Minor/Moderate/Severe/Extreme，旧版颜色）→ 1..4 */
    fun level(sev: String?, color: String?): Int = when (sev?.lowercase() ?: color?.lowercase()) {
        "minor", "blue", "white" -> 1
        "moderate", "yellow" -> 2
        "severe", "orange" -> 3
        "extreme", "red", "black" -> 4
        else -> 1
    }

    /**
     * [now] `/v7/weather/now` 的 now 对象；[hourly] `/v7/weather/24h` 的 hourly 数组；[minutely] `/v7/minutely/5m` 的整个回包；
     * [warnings] `/v7/warning/now` 的 warning 数组；[aqi] 空气质量指数（没有 -1）、[aqiText] 「良」之类；[place] 地名；[hhmm] 更新时间
     */
    fun build(place: String?, now: Map<String, Any?>, hourly: List<Any?>, minutely: Map<String, Any?>?, warnings: List<Any?>,
              aqi: Int, aqiText: String?, hhmm: String): WeatherOut {
        val temp = Json.int(now, "temp") ?: 0
        val ic = icon(Json.int(now, "icon"))
        val groups = hourly.take(6).map { Json.obj(it) }.mapNotNull { h ->
            val hour = Json.str(h, "fxTime")?.let { Regex("T(\\d{2}):").find(it)?.groupValues?.get(1)?.toIntOrNull() } ?: return@mapNotNull null
            MotoNav.WxGroup(hour, icon(Json.int(h, "icon")), Json.int(h, "temp") ?: 0, Json.int(h, "pop") ?: 0)
        }
        // 分钟级降水：5 分钟一格，mm → 0.01 mm
        val rain = minutely?.let { m -> Json.arr(m["minutely"]).take(24).map { Json.dbl(Json.obj(it), "precip")?.let { p -> (p * 100).toInt().coerceIn(0, 9999) } ?: -1 } } ?: emptyList()
        val ws = warnings.map { Json.obj(it) }
        val top = ws.maxByOrNull { level(Json.str(it, "severity"), Json.str(it, "severityColor")) }
        val lv = top?.let { level(Json.str(it, "severity"), Json.str(it, "severityColor")) } ?: 0
        val title = top?.let { Json.str(it, "title") ?: Json.str(it, "typeName") }
        val hash = title?.let { (it.hashCode().toLong() and 0x7FFFFFFF) } ?: 0L

        val images = linkedMapOf<Int, String?>()
        images[MotoNav.Slot.WX_PLACE] = listOfNotNull(place, Json.str(now, "text")).joinToString(" · ").ifEmpty { null }
        val wind = listOfNotNull(Json.str(now, "windDir"), Json.str(now, "windScale")?.let { "${it}级" }).joinToString(" ")
        images[MotoNav.Slot.WX_WIND] = listOfNotNull(wind.ifEmpty { null }, Json.str(now, "humidity")?.let { "湿度 $it%" }).joinToString(" · ").ifEmpty { null }
        images[MotoNav.Slot.WX_RAIN] = minutely?.let { Json.str(it, "summary") }
        images[MotoNav.Slot.WX_AIR] = if (aqi >= 0) "空气 ${aqiText ?: ""} $aqi".replace("  ", " ") else null
        images[MotoNav.Slot.WX_ALERT_TITLE] = title
        images[MotoNav.Slot.WX_ALERT_TEXT] = top?.let { Json.str(it, "text") }?.take(80)
        images[MotoNav.Slot.WX_ALERT_ADVICE] = top?.let { Json.str(it, "instruction") ?: Json.str(it, "advice") }?.take(60)

        return WeatherOut(
            images,
            MotoNav.weatherExtra(aqi, ws.size, lv, hash, rain),
            MotoNav.weather(ic, temp, hhmm, true, groups),
        )
    }
}
