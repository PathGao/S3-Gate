package io.github.pathgao.s3gate.core.nav

import io.github.pathgao.s3gate.core.gate.log.LogLine
import io.github.pathgao.s3gate.core.gate.log.ProtoLog
import io.github.pathgao.s3gate.core.gate.proto.MotoNav
import io.github.pathgao.s3gate.core.geo.PosFrame
import java.io.File
import java.time.ZoneOffset
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

/** 设计文档 §8 B5 验收 1：一组导航回调序列 → 消息序列（方向、推算节拍、去重、`#e` 节流、`C`） */
class NavBridgeTest {
    private val frame = PosFrame(30.25, 120.16)
    private fun bridge() = NavBridge(clock = { 1400 }, frame = { frame })
    private fun texts(o: List<NavOut>) = o.filterIsInstance<NavOut.Text>().map { it.msg }

    private fun info(t: Long, icon: Int, step: Int, remain: Int = 5000, s: Int = 600, lights: Int = 3, next: String? = "解放路") =
        NavEvent.Info(t, icon, step, remain, s, lights, next, "南山路")

    @Test fun directionAndAngle() {
        val b = bridge()
        assertEquals(listOf("R,300"), texts(b.on(info(0, 3, 300))).filter { !it.startsWith("#") })
        assertTrue("SL,120" in texts(b.on(info(1000, 4, 120))))
        assertTrue("L,80,-135" in texts(b.on(info(2000, 6, 80))))
        assertTrue("U,40" in texts(b.on(info(3000, 8, 40))))
        // ≥ 1000 米四舍五入到 100
        assertTrue("S,1300" in texts(b.on(info(4000, 9, 1260))))
    }

    @Test fun rightUTurn() {
        val b = bridge()
        assertTrue("U,40,180" in texts(b.on(info(0, 19, 40))))       // 右掉头
        assertTrue("U,30" in texts(b.on(info(1000, 8, 30))))          // 左掉头不带角度
        assertEquals("U,40,180", MotoNav.nav(MotoNav.Dir.U, 40, 180))
        assertEquals("U,40", MotoNav.nav(MotoNav.Dir.U, 40, -180))
        assertEquals("S,40", MotoNav.nav(MotoNav.Dir.S, 40, 180))
    }

    @Test fun roundabout() {
        val b = bridge()
        // 普通转向不发 #SC
        assertTrue(texts(b.on(info(0, 3, 300))).none { it.startsWith("#SC") })
        // 环岛右转：#SC 在方向距离前面，方向码照发 R（旧仪表画普通右转）
        val o = texts(b.on(info(1000, 22, 120)))
        assertEquals(listOf("#SC,1,90", "R,120"), o.filter { it.startsWith("#SC") || it.startsWith("R,") })
        // 同一个环岛不重发
        assertTrue(texts(b.on(info(2000, 22, 100))).none { it.startsWith("#SC") })
        // 重连补发带上环岛
        assertEquals("#SC,1,90", texts(b.resend()).first())
        // 出了环岛发 #SC,0
        assertTrue("#SC,0" in texts(b.on(info(3000, 9, 500))))
        // 不知道出口、左侧通行掉头
        assertTrue("#SC,1" in texts(b.on(info(4000, 11, 80))))
        val u = texts(b.on(info(5000, 28, 60)))
        assertTrue("#SC,2,180" in u && "U,60,180" in u, u.toString())
        // 到达收起
        val a = texts(b.on(NavEvent.Arrived(6000)))
        assertEquals(listOf("#SC,0", "A,0"), a.filter { !it.startsWith("#O") })
    }

    /** 架构 4：重连补发是一份完整快照（方向距离、行程、两张路名图），不靠增量；结束导航后没有快照（仪表断开时已清） */
    @Test fun resendIsFullSnapshot() {
        val b = bridge()
        b.on(info(0, 3, 300))
        b.on(info(5000, 3, 250))   // 增量之后
        val r = b.resend()
        val t = texts(r)
        assertTrue("R,250" in t, t.toString())
        assertTrue(t.any { it.startsWith("#e,") }, t.toString())
        val imgs = r.filterIsInstance<NavOut.Image>().map { it.slot }
        assertTrue(MotoNav.Slot.ROAD in imgs && MotoNav.Slot.BOTTOM in imgs, imgs.toString())
        // 同一份快照可以发任意多次（每次重连都发）
        assertEquals(r, b.resend())
        b.on(NavEvent.Ended(9000))
        assertTrue(b.resend().isEmpty())
    }

    @Test fun ringCodes() {
        val m = (0..70).associateWith { Maneuver.ring(it) }.filterValues { it != MotoNav.RING_OFF }
        assertEquals(mapOf(11 to "#SC,1", 12 to "#SC,1", 17 to "#SC,2", 18 to "#SC,2", 21 to "#SC,1,-90", 22 to "#SC,1,90",
            23 to "#SC,1,0", 24 to "#SC,1,-180", 25 to "#SC,2,-90", 26 to "#SC,2,90", 27 to "#SC,2,0", 28 to "#SC,2,180"), m)
        // 旧仪表看的方向码
        assertEquals(MotoNav.Dir.S to null, Maneuver.of(23))
        assertEquals(MotoNav.Dir.U to null, Maneuver.of(24))
        assertEquals(MotoNav.Dir.U to 180, Maneuver.of(28))
        assertEquals(MotoNav.Dir.SL to null, Maneuver.of(17))
    }

    @Test fun deadReckoningEvery100msAndDedup() {
        val b = bridge()
        b.on(NavEvent.Loc(0, LatLon(30.25, 120.16), 10f, 0f))
        b.on(info(0, 3, 300))
        val got = mutableListOf<String>()
        for (t in 100L..1100L step 100) got += texts(b.tick(t)).filter { it.startsWith("R,") }
        // 10 m/s：每 100 ms 少 1 米，290..299 共 10 条（1100 ms 那拍是 289）
        assertEquals((1..11).map { "R,${300 - it}" }, got)
        // 离上次真实值 ≥ 1.2 秒就不推算了
        assertTrue(texts(b.tick(1200)).none { it.startsWith("R,") })
        // 内容一样不发：同一个真实值再来一次
        val b2 = bridge()
        b2.on(info(0, 3, 300))
        assertTrue(texts(b2.on(info(1000, 3, 300))).none { it.startsWith("R,") })
    }

    @Test fun noReckoningWhenSlow() {
        val b = bridge()
        b.on(NavEvent.Loc(0, LatLon(30.25, 120.16), 0.4f, 0f))
        b.on(info(0, 2, 200))
        assertTrue((1..10).flatMap { texts(b.tick(it * 100L)) }.none { it.startsWith("L,") })
    }

    @Test fun tripThrottle() {
        val b = bridge()
        assertTrue(texts(b.on(info(0, 3, 300, remain = 5000))).any { it.startsWith("#e,5000,") })
        // 1 秒后剩余变了：3 秒内不发
        assertTrue(texts(b.on(info(1000, 3, 290, remain = 4990))).none { it.startsWith("#e") })
        assertTrue(texts(b.on(info(3000, 3, 270, remain = 4970))).any { it == "#e,4970,1410,3" })
        // 红绿灯数变了马上发
        assertTrue(texts(b.on(info(3500, 3, 265, remain = 4965, lights = 2))).any { it == "#e,4965,1410,2" })
    }

    @Test fun etaUsesLocalClock() {
        val b = NavBridge(clock = { 2350 }, frame = { frame })
        // 23:50 + 15 分钟 = 00:05
        assertTrue(texts(b.on(info(0, 3, 300, s = 900))).contains("#e,5000,5,3"))
    }

    @Test fun lanesCamsLimitLight() {
        val b = bridge()
        val sim = NavSim.demo()
        b.on(sim.route(0))
        b.on(NavEvent.Loc(0, LatLon(30.25, 120.16), 10f, 0f))
        assertEquals(listOf("#j,0f0f33"), texts(b.on(NavEvent.Lanes(0, listOf(0, 0, 3), listOf(255, 255, 3)))))
        assertTrue(texts(b.on(NavEvent.Lanes(10, listOf(0, 0, 3), listOf(255, 255, 3)))).isEmpty())
        assertEquals(listOf("#j"), texts(b.on(NavEvent.Lanes(20, emptyList(), emptyList()))))
        // 测速 60，离 800 米：10 m/s 时 20 秒 = 200 米，下限 500，800 米时不显示
        val far = NavEvent.Cam(LatLon(30.26, 120.16), 2, 60, 800)
        b.on(info(0, 3, 900, remain = 3000))
        texts(b.on(NavEvent.Cameras(0, listOf(far)))).let { o0 ->
            assertTrue(o0.none { it.startsWith("#k,") }, o0.toString())
            // 电子眼位置换到 #p 的坐标系
            assertTrue(o0.any { it.startsWith("#c,${frame.id},") && it.endsWith(",60,2") }, o0.toString())
        }
        val near = far.copy(distM = 450)
        val o = texts(b.on(NavEvent.Cameras(1000, listOf(near))))
        assertTrue("#k,60,450" in o, o.toString())
        // 推算：1 秒后 440
        texts(b.tick(2000)).let { assertTrue("#k,60,440" in it, it.toString()) }
        // 经过（距离 ≤ 0）发 #k
        texts(b.tick(47_000)).let { assertTrue("#k" in it, it.toString()) }
    }

    @Test fun lightWithin300() {
        val sim = NavSim.demo()
        val b = bridge()
        b.on(sim.route(0))
        // 第一段 700 米，690 米处有灯。剩 400 米时（已走 300）灯在 390 米外：不发；剩 200 米时 190
        assertTrue(texts(b.on(info(0, 3, 400, remain = sim.lengthM - 300))).none { it.startsWith("#g") })
        assertTrue("#g,190" in texts(b.on(info(1000, 3, 200, remain = sim.lengthM - 500))))
        // 过了灯（已走 695）发 #g 收起
        assertTrue("#g" in texts(b.on(info(2000, 4, 905, remain = sim.lengthM - 695))))
    }

    @Test fun rerouteFasterGps() {
        val b = bridge()
        b.on(info(0, 3, 300))
        assertEquals(listOf("#y,1"), texts(b.on(NavEvent.Rerouting(100, true))))
        assertTrue(texts(b.on(NavEvent.Rerouting(200, true))).isEmpty())
        assertEquals(listOf("#y,0"), texts(b.on(NavEvent.Rerouting(300, false))))
        assertEquals(listOf("#h,5"), texts(b.on(NavEvent.Faster(1000, 5))))
        assertTrue("#h" in texts(b.tick(31_000)))
        assertEquals(listOf("#x,1"), texts(b.on(NavEvent.GpsWeak(400, true))))
    }

    @Test fun arriveThenEnd() {
        val b = bridge()
        b.on(NavEvent.Loc(0, LatLon(30.25, 120.16), 10f, 0f))
        b.on(info(0, 15, 50))
        b.on(NavEvent.Loc(5000, LatLon(30.2504, 120.16), 12f, 0f))
        val o = b.on(NavEvent.Arrived(120_000))
        val t = o.filterIsInstance<NavOut.Text>()
        assertEquals("A,0", t.last().msg)
        assertTrue(t.first().msg.startsWith("#O") && t.first().event, t.toString())
        assertEquals("#O44/2/43", t.first().msg)
        // 到达后不再推算
        assertTrue(b.tick(120_100).isEmpty())
        val end = b.on(NavEvent.Ended(130_000))
        assertEquals("C", texts(end).single())
        assertTrue(end.contains(NavOut.Image(MotoNav.Slot.ROAD, null)))
        assertFalse(b.isActive)
    }

    @Test fun roadNameImage() {
        val b = bridge()
        val o = b.on(info(0, 3, 300, next = "解放路"))
        assertTrue(NavOut.Image(MotoNav.Slot.ROAD, "进入 解放路") in o)
        assertTrue(b.on(info(1000, 3, 290, next = "解放路")).none { it is NavOut.Image && it.slot == MotoNav.Slot.ROAD })
        assertTrue(NavOut.Image(MotoNav.Slot.ROAD, "沿 南山路 直行") in b.on(info(2000, 9, 1500, next = "解放路")))
    }

    @Test fun trafficOnRoute() {
        val b = bridge()
        val o = texts(b.on(NavSim.demo().route(0)))
        assertEquals(listOf("#u,700,1600,2"), o)
    }

    /**
     * 验收 2 的日志：模拟导航整条路线走一遍（每 100 ms 一拍），按协议日志格式写到 build/replay/nav_demo.log，
     * 给 tools/preview.sh --replay 出 moto_pixel 关键帧。同时检查整条路线的消息序列
     */
    @Test fun demoRouteLog() {
        val sim = NavSim.demo()
        val b = bridge()
        val lines = mutableListOf<LogLine>()
        val t0 = 1_796_500_000_000L   // 墙上时间只用来写时间戳
        fun emit(t: Long, o: List<NavOut>) = o.forEach {
            when (it) {
                is NavOut.Text -> lines += LogLine(t0 + t, true, it.msg)
                is NavOut.Image -> lines += LogLine(t0 + t, true, if (it.text == null) "[B ${it.slot} 0 clear]" else "[B ${it.slot} 0 200x30 \"${it.text}\"]")
            }
        }
        emit(0, b.on(sim.route(0)))
        var t = 0L
        var arrived = false
        val dir = File(System.getProperty("user.dir"), "build/replay").apply { mkdirs() }
        fun save(name: String) = File(dir, name).writeText(ProtoLog.export(lines, ZoneOffset.ofHours(8), listOf("NavSim.demo() 经 NavBridge，NavBridgeTest.demoRouteLog 生成")))
        var lastV = -1
        while (!arrived && t < 600_000) {
            if (t % 1000 == 0L) sim.step(t).forEach { e ->
                emit(t, b.on(e))
                if (e is NavEvent.Arrived) arrived = true
                // 车速、位置平时由 PhoneFeed 按手机 GPS 发（三模式都发），日志里照样补上，表盘才有车速、电子眼方位
                if (e is NavEvent.Loc) {
                    val v = Math.round(e.speedMps * 3.6f)
                    if (v != lastV) { lines += LogLine(t0 + t, true, "#v,$v"); lastV = v }
                    val (x, y) = frame.project(e.pos.lat, e.pos.lon)
                    lines += LogLine(t0 + t, true, "#p,${frame.id},$x,$y,${e.bearing.toInt()},$v")
                }
            }
            else emit(t, b.tick(t))
            // 关键帧：远处（第一个路口前 600 米）、≤ 100 米（还剩约 80 米）
            if (t == 10_000L) save("nav_far.log")
            if (t == 62_000L) save("nav_near.log")
            t += 100
        }
        save("nav_arrive.log")
        assertTrue(arrived)
        val msgs = lines.filter { !it.text.startsWith("[") && !it.text.startsWith("#v") && !it.text.startsWith("#p") }.map { it.text }
        // 方向依次出现：右转 → 左前 → 左转 → 掉头 → 直行（到终点）→ 到达
        val dirs = msgs.filter { Regex("^(L|R|SL|SR|U|S|A),").containsMatchIn(it) }.map { it.substringBefore(',') }.fold(mutableListOf<String>()) { a, d -> if (a.lastOrNull() != d) a += d; a }
        assertEquals(listOf("R", "SL", "L", "U", "S", "A"), dirs)
        assertTrue(msgs.any { it.startsWith("#k,60,") } && msgs.contains("#k"))
        assertTrue(msgs.any { it.startsWith("#g,") })
        assertTrue(msgs.any { it.startsWith("#j,") })
        // #e 最密 3 秒一条（红绿灯数变化除外）
        val es = lines.filter { it.text.startsWith("#e,") }
        val dense = es.zipWithNext().count { (a, c) -> c.wallMs - a.wallMs < 3000 && a.text.substringAfterLast(',') == c.text.substringAfterLast(',') }
        assertEquals(0, dense)
        // 每条单独一个 ATT 包，不超过 160 字节
        assertTrue(msgs.all { it.toByteArray().size <= 160 })
        emit(t + 5000, b.on(NavEvent.Ended(t + 5000)))
        save("nav_demo.log")
    }

    /** #SA 导航心跳：高德 4 秒内回调过才发，每 2 秒一条；停车时只有定位回调也照发；高德不回调了就停 */
    @Test fun navAlive() {
        val b = bridge()
        fun alive(o: List<NavOut>) = "#SA" in texts(o)
        assertTrue(alive(b.on(info(0, 9, 1500))))                     // 导航第一条信息就发
        assertFalse(alive(b.tick(500)))
        assertTrue(alive(b.tick(2000)))
        b.on(NavEvent.Loc(3000, LatLon(30.25, 120.16), 0f, 0f))       // 停着：方向距离不变不发，定位还在回调
        assertFalse(alive(b.tick(3500)))
        assertTrue(alive(b.tick(4000)))
        assertTrue(alive(b.tick(6000)))
        assertFalse(alive(b.tick(7100)))                              // 高德 4.1 秒没回调：停发，仪表 6 秒后显示「数据中断」
        assertFalse(alive(b.tick(9000)))
        assertTrue(alive(b.on(info(9500, 9, 1400))))                  // 又回调了：马上恢复
    }
}
