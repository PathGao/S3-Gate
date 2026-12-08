package io.github.pathgao.s3gate.core.phone

import io.github.pathgao.s3gate.core.gate.proto.MotoNav
import kotlin.coroutines.Continuation
import kotlin.coroutines.EmptyCoroutineContext
import kotlin.coroutines.startCoroutine
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** G10 天气兜底：Open-Meteo 固定样例回包 → 协议消息；兜底链的顺序。不联网 */
class OpenMeteoTest {
    /** 照 Open-Meteo /v1/forecast 文档的回包形状写的样例（杭州，傍晚转小雨） */
    private val sample = """
        {"latitude":30.25,"longitude":120.16,"generationtime_ms":0.3,"utc_offset_seconds":28800,"timezone":"Asia/Shanghai",
         "timezone_abbreviation":"GMT+8","elevation":12.0,
         "current_units":{"time":"iso8601","interval":"seconds","temperature_2m":"°C"},
         "current":{"time":"2026-12-08T17:15","interval":900,"temperature_2m":11.6,"relative_humidity_2m":78,"weather_code":3,
                    "wind_speed_10m":14.8,"wind_direction_10m":40,"is_day":1},
         "hourly_units":{"time":"iso8601"},
         "hourly":{"time":["2026-12-08T17:00","2026-12-08T18:00","2026-12-08T19:00","2026-12-08T20:00","2026-12-08T21:00","2026-12-08T22:00","2026-12-08T23:00","2026-12-09T00:00"],
                   "temperature_2m":[11.8,11.2,10.6,10.1,9.9,9.5,9.2,8.8],
                   "weather_code":[3,61,61,63,3,2,0,0],
                   "precipitation_probability":[20,55,70,80,40,15,5,null],
                   "is_day":[1,0,0,0,0,0,0,0]},
         "minutely_15_units":{"precipitation":"mm"},
         "minutely_15":{"time":["2026-12-08T17:15","2026-12-08T17:30","2026-12-08T17:45","2026-12-08T18:00","2026-12-08T18:15","2026-12-08T18:30","2026-12-08T18:45","2026-12-08T19:00"],
                        "precipitation":[0.0,0.0,0.3,0.6,0.9,null,1.2,0.0]}}
    """.trimIndent()

    @Test fun mapsSample() {
        val w = OpenMeteoMap.build(Json.obj(Json.parse(sample)), null, "17:16")
        // 阴 2、11.6 → 12 ℃；逐小时从 18 点起 6 组；夜里晴用夜间图标 10
        assertEquals("#W,2,12,17:16,H,6,18,3,11,55,19,3,11,70,20,3,10,80,21,2,10,40,22,11,10,15,23,10,9,5", w.main)
        // 15 分钟一格摊成 3 格：0.3 mm → 每格 0.1 mm = 10；null → -1
        val parts = w.extra.split(',')
        assertEquals("#WX", parts[0]); assertEquals("-1", parts[1]); assertEquals("0", parts[2])
        assertTrue(w.extra.endsWith(",0,0,0,0,0,0,10,10,10,20,20,20,30,30,30,-1,-1,-1,40,40,40,0,0,0"), w.extra)
        assertEquals("阴", w.images[MotoNav.Slot.WX_PLACE])
        assertEquals("东北风 3级 · 湿度 78%", w.images[MotoNav.Slot.WX_WIND])
        assertNull(w.images[MotoNav.Slot.WX_AIR])
        assertTrue(MotoNav.Slot.WX_ALERT_TITLE in w.images)   // 预警栏照样清空
    }

    @Test fun placeWhenKnown() {
        assertEquals("西湖区 · 阴", OpenMeteoMap.build(Json.obj(Json.parse(sample)), "西湖区", "17:16").images[MotoNav.Slot.WX_PLACE])
    }

    @Test fun codes() {
        assertEquals(0, OpenMeteoMap.icon(0)); assertEquals(10, OpenMeteoMap.icon(0, day = false))
        assertEquals(11, OpenMeteoMap.icon(2, day = false))
        assertEquals(4, OpenMeteoMap.icon(65)); assertEquals(5, OpenMeteoMap.icon(95)); assertEquals(6, OpenMeteoMap.icon(75))
        assertEquals(7, OpenMeteoMap.icon(45)); assertEquals(8, OpenMeteoMap.icon(67)); assertEquals(2, OpenMeteoMap.icon(null))
        assertEquals(0, OpenMeteoMap.beaufort(0.5)); assertEquals(3, OpenMeteoMap.beaufort(14.8)); assertEquals(12, OpenMeteoMap.beaufort(130.0))
        assertEquals("北风", OpenMeteoMap.windDir(350.0)); assertEquals("西南风", OpenMeteoMap.windDir(225.0))
        assertTrue(OpenMeteoMap.query(30.2467, 120.1612).contains("latitude=30.25&longitude=120.16"))
    }

    @Test fun badResponseThrows() {
        val r = runCatching { OpenMeteoMap.build(Json.obj(Json.parse("""{"error":true,"reason":"x"}""")), null, "00:00") }
        assertTrue(r.isFailure)
    }

    private val a = WeatherOut(emptyMap(), "#WX,a", "#W,a")
    private val b = WeatherOut(emptyMap(), "#WX,b", "#W,b")
    private val old = WeatherOut(emptyMap(), "#WX,old", "#W,old")

    /** core 不带协程库：这里的假来源都不真挂起，直接跑完拿结果 */
    private fun <T> runBlocking(block: suspend () -> T): T {
        var r: Result<T>? = null
        block.startCoroutine(Continuation(EmptyCoroutineContext) { r = it })
        return r!!.getOrThrow()
    }

    @Test fun chain() = runBlocking {
        // 和风成功：不查 Open-Meteo
        var om = 0
        val r1 = WeatherChain.run({ Result.success(a) }, { om++; Result.success(b) }, null, -1)
        assertEquals(WeatherSource.QWEATHER, r1.source); assertEquals(a, r1.out); assertEquals(0, om)
        // 没 Key → Open-Meteo
        val r2 = WeatherChain.run(null, { Result.success(b) }, null, -1)
        assertEquals(WeatherSource.OPEN_METEO, r2.source); assertEquals("用备用天气服务", r2.note)
        // 和风失败 → Open-Meteo
        val r3 = WeatherChain.run({ Result.failure(IllegalStateException("HTTP 403")) }, { Result.success(b) }, null, -1)
        assertEquals(b, r3.out); assertTrue("HTTP 403" in r3.note)
        // 都失败，旧数据 1 小时内 → 用旧的
        val fail: suspend () -> Result<WeatherOut> = { Result.failure(java.io.IOException("断网")) }
        val r4 = WeatherChain.run(fail, fail, old, 3_600_000)
        assertEquals(WeatherSource.CACHE, r4.source); assertEquals(old, r4.out)
        // 旧数据超过 3 小时 → 不发
        val r5 = WeatherChain.run(fail, fail, old, 4 * 3_600_000L)
        assertNull(r5.out); assertTrue("断网" in r5.note)
    }
}
