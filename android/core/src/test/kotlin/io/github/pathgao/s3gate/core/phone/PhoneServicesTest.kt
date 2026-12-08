package io.github.pathgao.s3gate.core.phone

import io.github.pathgao.s3gate.core.gate.proto.MotoNav
import java.time.ZoneOffset
import java.time.ZonedDateTime
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class PhoneServicesTest {
    private fun utc(y: Int, mo: Int, d: Int, h: Int, mi: Int, tz: Int = 8) =
        ZonedDateTime.of(y, mo, d, h, mi, 0, 0, ZoneOffset.ofHours(tz)).toInstant().toEpochMilli()

    @Test fun sunTimesHangzhou() {
        // 杭州 2026-12-07：日出约 06:43，日落约 16:58（北京时间）
        val r = SunTimes.of(utc(2026, 12, 7, 12, 0), 30.25, 120.16)
        val rise = java.time.Instant.ofEpochMilli(r.riseUtcMs!!).atZone(ZoneOffset.ofHours(8))
        val set = java.time.Instant.ofEpochMilli(r.setUtcMs!!).atZone(ZoneOffset.ofHours(8))
        assertEquals(2026 to 12, rise.year to rise.monthValue)
        assertTrue(rise.hour * 60 + rise.minute in (6 * 60 + 35)..(6 * 60 + 52), rise.toString())
        assertTrue(set.hour * 60 + set.minute in (16 * 60 + 50)..(17 * 60 + 6), set.toString())
        assertTrue(SunTimes.isNight(utc(2026, 12, 7, 6, 0), 30.25, 120.16))
        assertFalse(SunTimes.isNight(utc(2026, 12, 7, 7, 30), 30.25, 120.16))
        assertFalse(SunTimes.isNight(utc(2026, 12, 7, 16, 30), 30.25, 120.16))
        assertTrue(SunTimes.isNight(utc(2026, 12, 7, 17, 30), 30.25, 120.16))
        assertTrue(SunTimes.isNight(utc(2026, 12, 7, 23, 59), 30.25, 120.16))
        // 极夜 / 极昼
        assertTrue(SunTimes.isNight(utc(2026, 12, 21, 12, 0, 0), 78.0, 15.0))
        assertFalse(SunTimes.isNight(utc(2026, 6, 21, 0, 0, 0), 78.0, 15.0))
    }

    @Test fun nightFeedOnlyOnChange() {
        val f = NightFeed()
        assertEquals("#n,0", f.update(false))
        assertNull(f.update(false))
        assertEquals("#n,1", f.update(true))
        assertEquals("#n,1", f.resend())
    }

    @Test fun notifyRules() {
        val r = NotifyRules()
        val ok = setOf("com.tencent.mm", "com.android.mms")
        val a = r.offer(PhoneNote("com.tencent.mm", "张三", "晚上一起吃饭吗", 0), ok, null)
        assertNotNull(a)
        assertEquals("#SN,1,1,0", a.msg)
        // 同一个 App 3 秒内
        assertNull(r.offer(PhoneNote("com.tencent.mm", "李四", "在吗", 2000), ok, null))
        assertEquals("同一个 App 3 秒内只发 1 条", r.lastReason)
        // 别的 App 不受影响
        assertEquals("#SN,2,3,1", r.offer(PhoneNote("com.android.mms", "10086", "话费", 2100, silent = true), ok, null)!!.msg)
        assertNull(r.offer(PhoneNote("com.example", "x", "y", 9000), ok, null))
        // 导航中离路口 150 米：不发
        assertNull(r.offer(PhoneNote("com.tencent.mm", "张三", "到了吗", 9000), ok, 150))
        assertEquals("导航中快到路口", r.lastReason)
        assertNotNull(r.offer(PhoneNote("com.tencent.mm", "张三", "到了吗", 9100), ok, 250))
        // 正文前 60 字、空白压成一个
        val long = r.offer(PhoneNote("com.android.mms", null, "啊".repeat(100) + "\n\n尾", 20_000), ok, null)!!
        assertEquals(60, long.body!!.length)
        assertEquals("短信", long.title)
    }

    @Test fun noteIdWraps() {
        val r = NotifyRules(minGapMs = 0)
        var last = ""
        repeat(256) { last = r.offer(PhoneNote("com.tencent.mm", "a", "b", it.toLong()), setOf("com.tencent.mm"), null)!!.msg }
        assertEquals("#SN,1,1,0", last)
    }

    @Test fun twoLines() {
        val fits = { s: String -> s.length <= 10 }
        assertEquals("短句", NotifyRules.twoLines("短句", fits))
        assertEquals("0123456789\nabc", NotifyRules.twoLines("0123456789abc", fits))
        assertEquals("0123456789\nabcdefghi…", NotifyRules.twoLines("0123456789abcdefghijklmn", fits))
    }

    @Test fun music() {
        val f = MusicFeed()
        val (m, img) = f.update(MusicNow(true, true, "晴天", "周杰伦"))
        assertEquals("#Z,1,1,7", m)
        assertEquals(mapOf(MotoNav.Slot.SONG to "晴天", MotoNav.Slot.ARTIST to "周杰伦"), img)
        val (m2, img2) = f.update(MusicNow(true, false, "晴天", "周杰伦"))
        assertEquals("#Z,1,0,7", m2); assertTrue(img2.isEmpty())
        val (m3, img3) = f.update(MusicNow(true, false, "晴天", "周杰伦"), force = true)
        assertEquals("#Z,1,0,7", m3); assertEquals(2, img3.size)
        assertEquals("#Z,0,0,0", f.update(MusicNow(false, false, null, null)).first)
        assertEquals("#ZACK,5", MusicFeed.ack(false, null))
        assertEquals("#ZACK,3", MusicFeed.ack(true, true))
        assertEquals("#ZACK,4", MusicFeed.ack(true, false))
    }

    @Test fun weatherFromQWeatherJson() {
        val now = Json.obj(Json.obj(Json.parse(NOW))["now"])
        val hourly = Json.arr(Json.obj(Json.parse(H24))["hourly"])
        val minutely = Json.obj(Json.parse(MIN))
        val warn = Json.arr(Json.obj(Json.parse(WARN))["warning"])
        val w = WeatherMap.build("西湖区", now, hourly, minutely, warn, 52, "良", "14:05")
        assertEquals("#W,3,12,14:05,H,3,15,3,12,80,16,1,13,20,17,11,11,0", w.main)
        assertTrue(w.extra.startsWith("#WX,52,1,2,4,"), w.extra)
        assertTrue(w.extra.endsWith(",21,0,-1,150"), w.extra)
        assertEquals("西湖区 · 小雨", w.images[MotoNav.Slot.WX_PLACE])
        assertEquals("东北风 3级 · 湿度 88%", w.images[MotoNav.Slot.WX_WIND])
        assertEquals("15 分钟后雨停", w.images[MotoNav.Slot.WX_RAIN])
        assertEquals("空气 良 52", w.images[MotoNav.Slot.WX_AIR])
        assertEquals("杭州市气象台发布大风黄色预警", w.images[MotoNav.Slot.WX_ALERT_TITLE])
        assertEquals(listOf(0, 10, 11, 1, 2, 3, 4, 5, 6, 7, 8, 9), listOf(100, 150, 151, 101, 104, 305, 307, 302, 400, 501, 404, 503).map(WeatherMap::icon))
    }

    companion object {
        // 字段照和风 v7 文档的示例回包，删掉了不用的字段
        const val NOW = """{"code":"200","updateTime":"2026-12-07T14:00+08:00","now":{"obsTime":"2026-12-07T13:55+08:00","temp":"12","feelsLike":"10","icon":"305","text":"小雨","windDir":"东北风","windScale":"3","humidity":"88","precip":"0.2"}}"""
        const val H24 = """{"code":"200","hourly":[{"fxTime":"2026-12-07T15:00+08:00","temp":"12","icon":"305","pop":"80"},{"fxTime":"2026-12-07T16:00+08:00","temp":"13","icon":"101","pop":"20"},{"fxTime":"2026-12-07T17:00+08:00","temp":"11","icon":"151","pop":"0"}]}"""
        const val MIN = """{"code":"200","summary":"15 分钟后雨停","minutely":[{"fxTime":"2026-12-07T14:05+08:00","precip":"0.21","type":"rain"},{"fxTime":"2026-12-07T14:10+08:00","precip":"0.00","type":"rain"},{"fxTime":"2026-12-07T14:15+08:00","precip":null},{"fxTime":"2026-12-07T14:20+08:00","precip":"1.5","type":"rain"}]}"""
        const val WARN = """{"code":"200","warning":[{"id":"1","sender":"杭州市气象台","title":"杭州市气象台发布大风黄色预警","severity":"Moderate","severityColor":"Yellow","typeName":"大风","text":"预计今天下午到夜里有 7 级阵风。","instruction":"注意防风。"}]}"""
    }
}
