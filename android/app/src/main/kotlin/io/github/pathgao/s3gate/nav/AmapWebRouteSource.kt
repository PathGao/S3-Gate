package io.github.pathgao.s3gate.nav

import android.util.Log
import io.github.pathgao.s3gate.core.route.AmapWebRoute
import io.github.pathgao.s3gate.core.route.OriginalRoute
import io.github.pathgao.s3gate.core.route.OriginalRouteSource
import io.github.pathgao.s3gate.core.route.SharedTrip
import java.net.HttpURLConnection
import java.net.URL
import java.util.UUID

/**
 * 原路线来源（G16）：读高德手机网页的内部接口（[AmapWebRoute]）。只连 *.amap.com、不跟随跳转、不带任何 Key。
 * 遇到人机验证、超时、非 200、数据不对都判失败，选路页按起终点重新规划并显示原因。在后台线程调。
 */
object AmapWebRouteSource : OriginalRouteSource {
    private const val TAG = "S3GateRoute"
    private const val UA = "Mozilla/5.0 (Linux; Android 14) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0 Mobile Safari/537.36"
    private const val MAX_BYTES = 8 * 1024 * 1024

    override fun load(trip: SharedTrip): Result<OriginalRoute> {
        val url = AmapWebRoute.url(trip, UUID.randomUUID().toString())
            ?: return Result.failure(IllegalStateException(when {
                trip.elebike -> "电动车分享没有原路线，已按起终点重新规划"
                trip.shareParam.isNullOrBlank() -> "这条分享只带起终点、没有原路线，已按起终点重新规划"
                else -> "分享里缺起点，读不了原路线，已按起终点重新规划"
            }))
        val body = runCatching { get(url) }.getOrElse { e ->
            Log.i(TAG, "原路线请求失败：${e.message}")
            return Result.failure(if (e is AmapWebRoute.NeedVerify) e else IllegalStateException("读分享的原路线失败（${e.message}），已按起终点重新规划"))
        }
        return AmapWebRoute.parse(trip.mode, body, trip.pathIdx).also { r ->
            Log.i(TAG, r.fold({ "原路线：${it.pts.size} 点、${it.roads.size} 条路、${it.lengthM} 米" }, { "原路线解析失败：${it.message}" }))
        }
    }

    private fun get(url: String): String {
        val host = URL(url).host
        require(host == "amap.com" || host.endsWith(".amap.com")) { "不是地图分享的网址" }
        val c = URL(url).openConnection() as HttpURLConnection
        try {
            c.instanceFollowRedirects = false
            c.connectTimeout = 10_000; c.readTimeout = 15_000
            c.setRequestProperty("User-Agent", UA)
            c.setRequestProperty("Accept", "application/json, text/plain, */*")
            c.setRequestProperty("Accept-Language", "zh-CN,zh;q=0.9")
            val code = c.responseCode
            // 跳转多半是去验证页
            if (code in 300..399) throw if ((c.getHeaderField("Location") ?: "").let(AmapWebRoute::isVerifyPage)) AmapWebRoute.NeedVerify() else IllegalStateException("网页返回 $code")
            if (code != 200) throw IllegalStateException("网页返回 $code")
            val out = java.io.ByteArrayOutputStream()
            c.inputStream.use { s ->
                val buf = ByteArray(16 * 1024)
                while (true) { val n = s.read(buf); if (n < 0) break; out.write(buf, 0, n); require(out.size() <= MAX_BYTES) { "返回太大" } }
            }
            return out.toString(Charsets.UTF_8.name())
        } finally { c.disconnect() }
    }
}
