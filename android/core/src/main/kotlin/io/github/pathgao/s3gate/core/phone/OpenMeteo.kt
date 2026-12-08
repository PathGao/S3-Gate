package io.github.pathgao.s3gate.core.phone

import io.github.pathgao.s3gate.core.gate.proto.MotoNav
import java.util.Locale
import kotlin.math.roundToInt

/**
 * 天气兜底（G10）：Open-Meteo（免 Key）的 `/v1/forecast` 回包 → [WeatherOut]，和和风那份同样的消息。
 * Open-Meteo 没有地名、空气质量、预警、降雨文字：这几栏留空（仪表显示「--」或不显示），`#WX` 的 AQI 给 -1、预警 0。
 * 分钟级降水用 `minutely_15`（15 分钟一格，mm）：每格摊成协议的 3 格 5 分钟（0.01 mm）。
 * 请求参数见 [query]；拉数据在 :app 的 WeatherFeed，这里只做映射，单测用固定样例 JSON
 */
object OpenMeteoMap {
    /** 查询串（不含主机）。坐标保留两位小数（约 1 km），够天气用，也少给出去精确位置 */
    fun query(lat: Double, lon: Double): String = String.format(Locale.US,
        "/v1/forecast?latitude=%.2f&longitude=%.2f&current=temperature_2m,relative_humidity_2m,weather_code,wind_speed_10m,wind_direction_10m,is_day" +
            "&hourly=temperature_2m,weather_code,precipitation_probability,is_day&minutely_15=precipitation" +
            "&forecast_hours=8&forecast_minutely_15=8&timezone=auto", lat, lon)

    /** WMO 天气代码（Open-Meteo 文档的 weather_code）→ 协议 0–11；[day] 为假时晴、多云用夜间图标 */
    fun icon(code: Int?, day: Boolean = true): Int = when (code) {
        0 -> if (day) 0 else 10
        1, 2 -> if (day) 1 else 11
        3 -> 2
        45, 48 -> 7
        56, 57, 66, 67 -> 8
        51, 53, 55, 61, 63, 80, 81 -> 3
        65, 82 -> 4
        71, 73, 75, 77, 85, 86 -> 6
        95, 96, 99 -> 5
        else -> 2
    }

    fun text(code: Int?): String? = when (code) {
        0 -> "晴"; 1 -> "晴间多云"; 2 -> "多云"; 3 -> "阴"; 45, 48 -> "雾"
        51, 53, 55 -> "毛毛雨"; 56, 57 -> "冻毛毛雨"; 61 -> "小雨"; 63 -> "中雨"; 65 -> "大雨"; 66, 67 -> "冻雨"
        71 -> "小雪"; 73 -> "中雪"; 75 -> "大雪"; 77 -> "米雪"; 80, 81 -> "阵雨"; 82 -> "强阵雨"; 85, 86 -> "阵雪"
        95 -> "雷阵雨"; 96, 99 -> "雷阵雨伴冰雹"
        else -> null
    }

    /** 风向（度，风吹来的方向）→「东北风」 */
    fun windDir(deg: Double?): String? {
        deg ?: return null
        val names = arrayOf("北", "东北", "东", "东南", "南", "西南", "西", "西北")
        return names[(((deg % 360 + 360) % 360 + 22.5) / 45).toInt() % 8] + "风"
    }

    /** km/h → 蒲福风级 0–12 */
    fun beaufort(kmh: Double): Int {
        val up = doubleArrayOf(1.0, 6.0, 12.0, 20.0, 29.0, 39.0, 50.0, 62.0, 75.0, 89.0, 103.0, 118.0)
        return up.count { kmh >= it }
    }

    /** [j] 整个回包；[place] 地名（手机能反查就给，没有 null）；[hhmm] 更新时间 */
    fun build(j: Map<String, Any?>, place: String?, hhmm: String): WeatherOut {
        val cur = Json.obj(j["current"])
        require(cur.isNotEmpty()) { "天气回包没有 current" }
        val code = Json.int(cur, "weather_code")
        val day = (Json.int(cur, "is_day") ?: 1) != 0
        val temp = Json.dbl(cur, "temperature_2m")?.roundToInt() ?: 0
        val now = Json.str(cur, "time")

        val h = Json.obj(j["hourly"])
        val times = Json.arr(h["time"]).map { it?.toString() }
        val hTemp = Json.arr(h["temperature_2m"]); val hCode = Json.arr(h["weather_code"])
        val hPop = Json.arr(h["precipitation_probability"]); val hDay = Json.arr(h["is_day"])
        // 逐小时从「现在」之后的整点开始（和风 24h 也是从下一个整点起），最多 6 组
        val groups = times.indices.filter { i -> times[i] != null && (now == null || times[i]!! > now) }.take(6).mapNotNull { i ->
            val hour = times[i]?.let { Regex("T(\\d{2}):").find(it)?.groupValues?.get(1)?.toIntOrNull() } ?: return@mapNotNull null
            val d = (hDay.getOrNull(i) as? Double)?.let { it != 0.0 } ?: true
            MotoNav.WxGroup(hour, icon((hCode.getOrNull(i) as? Double)?.toInt(), d), (hTemp.getOrNull(i) as? Double)?.roundToInt() ?: 0,
                (hPop.getOrNull(i) as? Double)?.roundToInt() ?: 0)
        }

        // 15 分钟一格 → 3 格 5 分钟；没数据的格 -1
        val rain = Json.arr(Json.obj(j["minutely_15"])["precipitation"]).take(8).flatMap { v ->
            val mm = v as? Double
            List(3) { if (mm == null) -1 else (mm / 3 * 100).roundToInt().coerceIn(0, 9999) }
        }

        val images = linkedMapOf<Int, String?>()
        images[MotoNav.Slot.WX_PLACE] = listOfNotNull(place, text(code)).joinToString(" · ").ifEmpty { null }
        val wind = Json.dbl(cur, "wind_speed_10m")?.let { v -> listOfNotNull(windDir(Json.dbl(cur, "wind_direction_10m")), "${beaufort(v)}级").joinToString(" ") }
        images[MotoNav.Slot.WX_WIND] = listOfNotNull(wind, Json.int(cur, "relative_humidity_2m")?.let { "湿度 $it%" }).joinToString(" · ").ifEmpty { null }
        images[MotoNav.Slot.WX_RAIN] = null
        images[MotoNav.Slot.WX_AIR] = null
        images[MotoNav.Slot.WX_ALERT_TITLE] = null
        images[MotoNav.Slot.WX_ALERT_TEXT] = null
        images[MotoNav.Slot.WX_ALERT_ADVICE] = null

        return WeatherOut(images, MotoNav.weatherExtra(-1, 0, 0, 0L, rain), MotoNav.weather(icon(code, day), temp, hhmm, true, groups))
    }
}

/** 天气这次从哪来（界面显示） */
enum class WeatherSource(val label: String) { QWEATHER("天气服务"), OPEN_METEO("备用天气服务"), CACHE("上次的") }

data class WeatherResult(val out: WeatherOut?, val source: WeatherSource?, val note: String)

/**
 * 天气兜底链（G10）：
 * 1. 有和风 Key → 和风；成功就用。
 * 2. 没 Key 或和风失败 → Open-Meteo（免 Key）。
 * 3. 都失败 → 上次成功的那份，不超过 [staleMs]（默认 3 小时）就照发并标「上次的」；更旧的不发，只报错。
 * 定位由调用方先解决（GPS 最近一次 → 系统缓存位置；都没有就不查）。纯逻辑，单测用假的两个来源
 */
object WeatherChain {
    const val STALE_MS = 3 * 3600_000L

    suspend fun run(
        qweather: (suspend () -> Result<WeatherOut>)?,
        openMeteo: suspend () -> Result<WeatherOut>,
        cached: WeatherOut?, cachedAgeMs: Long, staleMs: Long = STALE_MS,
    ): WeatherResult {
        val q = qweather?.invoke()
        // 界面上不写服务商名字（oil-ui 评审 V3）
        q?.getOrNull()?.let { return WeatherResult(it, WeatherSource.QWEATHER, "天气服务") }
        val why = q?.let { "天气服务失败（${it.exceptionOrNull()?.message}）" }
        val o = openMeteo()
        o.getOrNull()?.let { return WeatherResult(it, WeatherSource.OPEN_METEO, listOfNotNull(why, "用备用天气服务").joinToString("，")) }
        val why2 = listOfNotNull(why, "备用天气服务也失败（${o.exceptionOrNull()?.message}）").joinToString("，")
        if (cached != null && cachedAgeMs in 0 until staleMs) return WeatherResult(cached, WeatherSource.CACHE, "$why2，先用 ${cachedAgeMs / 60_000} 分钟前的")
        return WeatherResult(null, null, why2)
    }
}
