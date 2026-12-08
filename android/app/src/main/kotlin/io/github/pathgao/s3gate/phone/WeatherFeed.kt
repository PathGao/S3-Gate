package io.github.pathgao.s3gate.phone

import io.github.pathgao.s3gate.BuildConfig
import io.github.pathgao.s3gate.core.nav.LatLon
import io.github.pathgao.s3gate.core.phone.Json
import io.github.pathgao.s3gate.core.phone.OpenMeteoMap
import io.github.pathgao.s3gate.core.phone.WeatherChain
import io.github.pathgao.s3gate.core.phone.WeatherResult
import io.github.pathgao.s3gate.core.phone.WeatherMap
import io.github.pathgao.s3gate.core.phone.WeatherOut
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.net.HttpURLConnection
import java.net.URL
import java.time.LocalTime
import java.time.format.DateTimeFormatter
import java.util.Locale
import java.util.zip.GZIPInputStream

/**
 * 天气（协议 2.9）：和风天气 v7（实况、逐小时、分钟级降水、预警、空气质量）+ 城市查询，拼成 [WeatherOut]。
 * Key 在 local.properties 的 qweather.key（主机 qweather.host，默认 devapi.qweather.com）。没 OkHttp（本机缓存没有），用 HttpURLConnection。
 * URL 含 Key，不写日志。
 *
 * 兜底（G10，[WeatherChain]）：没和风 Key 或和风失败 → Open-Meteo（免 Key，api.open-meteo.com）→ 3 小时内上次成功的那份 → 报错。
 * 定位由 PhoneHub 给（GPS 最近一次 → 系统缓存位置）
 */
object WeatherFeed {
    const val NEED_KEY = "需要天气服务 Key：在 android/local.properties 填 qweather.key（以及控制台给的 qweather.host）后重新编译，见 android/docs/B5.md"

    val hasKey get() = BuildConfig.QWEATHER_KEY.isNotEmpty()

    /** 走一遍兜底链。[cached] 上次成功的那份和它的年龄 */
    suspend fun fetchAny(pos: LatLon, cached: WeatherOut?, cachedAgeMs: Long): WeatherResult =
        WeatherChain.run(if (hasKey) ({ fetch(pos) }) else null, { openMeteo(pos) }, cached, cachedAgeMs)

    /** Open-Meteo 当前 + 逐小时 + 15 分钟降水；地名它不给，留空 */
    suspend fun openMeteo(pos: LatLon): Result<WeatherOut> = withContext(Dispatchers.IO) {
        runCatching {
            val c = URL("https://api.open-meteo.com" + OpenMeteoMap.query(pos.lat, pos.lon)).openConnection() as HttpURLConnection
            c.connectTimeout = 6_000; c.readTimeout = 6_000
            try {
                val code = c.responseCode
                check(code in 200..299) { "备用天气服务 HTTP $code" }
                val s = c.inputStream.use { it.readBytes().toString(Charsets.UTF_8) }
                val hhmm = LocalTime.now().format(DateTimeFormatter.ofPattern("HH:mm"))
                OpenMeteoMap.build(Json.obj(Json.parse(s)), null, hhmm)
            } finally { c.disconnect() }
        }.recoverCatching { e ->
            throw if (e is java.net.UnknownHostException || e is java.net.SocketTimeoutException || e is java.net.ConnectException)
                IllegalStateException("连不上，手机没联网或信号差") else e
        }
    }

    suspend fun fetch(pos: LatLon): Result<WeatherOut> = withContext(Dispatchers.IO) {
        runCatching {
            check(hasKey) { NEED_KEY }
            val loc = String.format(Locale.US, "%.2f,%.2f", pos.lon, pos.lat)
            val host = "https://${BuildConfig.QWEATHER_HOST}"
            val now = Json.obj(Json.obj(get("$host/v7/weather/now?location=$loc"))["now"])
            val hourly = Json.arr(Json.obj(get("$host/v7/weather/24h?location=$loc"))["hourly"])
            val minutely = runCatching { Json.obj(get("$host/v7/minutely/5m?location=$loc")) }.getOrNull()
            val warnings = runCatching { Json.arr(Json.obj(get("$host/v7/warning/now?location=$loc"))["warning"]) }.getOrDefault(emptyList())
            val air = runCatching { Json.obj(Json.obj(get("$host/v7/air/now?location=$loc"))["now"]) }.getOrNull()
            val place = runCatching {
                val geoHost = if (BuildConfig.QWEATHER_HOST.endsWith("qweatherapi.com")) host else "https://geoapi.qweather.com"
                val l = Json.arr(Json.obj(get("$geoHost/v2/city/lookup?location=$loc"))["location"]).firstOrNull()?.let { Json.obj(it) }
                l?.let { Json.str(it, "name") }
            }.getOrNull()
            val hhmm = LocalTime.now().format(DateTimeFormatter.ofPattern("HH:mm"))
            WeatherMap.build(place, now, hourly, minutely, warnings, air?.let { Json.int(it, "aqi") } ?: -1, air?.let { Json.str(it, "category") }, hhmm)
        }
    }

    private fun get(url: String): Any? {
        val c = URL(if (url.contains('?')) "$url&key=${BuildConfig.QWEATHER_KEY}" else "$url?key=${BuildConfig.QWEATHER_KEY}").openConnection() as HttpURLConnection
        c.connectTimeout = 6_000; c.readTimeout = 6_000
        c.setRequestProperty("Accept-Encoding", "gzip")
        try {
            val code = c.responseCode
            val raw = (if (code in 200..299) c.inputStream else c.errorStream) ?: error("天气服务没有回包（HTTP $code）")
            val s = (if (c.contentEncoding == "gzip") GZIPInputStream(raw) else raw).use { it.readBytes().toString(Charsets.UTF_8) }
            check(code in 200..299) { "天气服务 HTTP $code" }
            val j = Json.parse(s)
            val api = Json.str(Json.obj(j), "code")
            check(api == null || api == "200") { "天气服务返回 $api" }
            return j
        } finally { c.disconnect() }
    }
}
