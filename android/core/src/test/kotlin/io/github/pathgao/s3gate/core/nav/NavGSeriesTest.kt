package io.github.pathgao.s3gate.core.nav

import io.github.pathgao.s3gate.core.geo.PosFrame
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

/** G1 安全提示、G3 更快路线、G6 巡航、G12 模拟暂停调速、G4 播报焦点 */
class NavGSeriesTest {
    private val frame = PosFrame(30.25, 120.16)
    private fun bridge() = NavBridge(clock = { 1400 }, frame = { frame })
    private fun texts(o: List<NavOut>) = o.filterIsInstance<NavOut.Text>().map { it.msg }
    private fun info(t: Long) = NavEvent.Info(t, 9, 500, 5000, 600, 3, "解放路", "南山路")
    private fun at(dN: Double, dE: Double = 0.0) = NavSim.move(NavSim.move(LatLon(30.25, 120.16), 0.0, dN), 90.0, dE)
    private fun camsOf(msg: String): List<List<Int>> = msg.removePrefix("#c,").split(',').drop(1).map { it.toInt() }.chunked(4)

    @Test fun facilityTable() {
        assertEquals(16, Facility.icon(20))
        assertEquals(17, Facility.icon(16))
        assertEquals(24, Facility.icon(58))
        // 认不出的给 25，不丢
        assertEquals(25, Facility.icon(999))
        assertTrue(Facility.isCamera(4))
        assertFalse(Facility.isCamera(20))
        assertEquals("隧道", Facility.name(24))
    }

    @Test fun facilitiesMergeWithCamerasByDistance() {
        val b = bridge()
        b.on(info(0))
        val cam = NavEvent.Cam(at(400.0), 2, 60, 400)
        b.on(NavEvent.Cameras(0, listOf(cam)))
        val o = texts(b.on(NavEvent.Facilities(100, listOf(NavEvent.Cam(at(200.0), 16, 0, 200), NavEvent.Cam(at(800.0), 24, 0, 800)), true)))
        val c = o.single { it.startsWith("#c,") }
        // 按距离：弯道 200、电子眼 400、隧道 800；安全提示限速 0
        assertEquals(listOf(16, 2, 24), camsOf(c).map { it[3] })
        assertEquals(listOf(0, 60, 0), camsOf(c).map { it[2] })
        assertEquals((frame.project(at(200.0).lat, at(200.0).lon).second / 10).toInt(), camsOf(c)[0][1])   // `#p` 同一坐标系，米
        // 单个更新按位置合并，不重复
        assertTrue(texts(b.on(NavEvent.Facilities(200, listOf(NavEvent.Cam(at(200.0), 16, 0, 190)), false))).none { it.startsWith("#c") })
        // 20 秒没再报：去掉，只剩电子眼
        val after = texts(b.tick(20_200)).single { it.startsWith("#c") }
        assertEquals(listOf(2), camsOf(after).map { it[3] })
    }

    @Test fun atMostTen() {
        val b = bridge()
        b.on(info(0))
        val many = (1..14).map { NavEvent.Cam(at(it * 50.0), 25, 0, it * 50) }
        val c = texts(b.on(NavEvent.Facilities(0, many, true))).single { it.startsWith("#c,") }
        assertEquals(10, camsOf(c).size)
    }

    @Test fun fasterAndAccept() {
        val b = bridge()
        b.on(info(0))
        assertEquals(listOf("#h,4"), texts(b.on(NavEvent.Faster(1000, 4))))
        assertEquals(4, b.view.faster)
        // 用户换了：收起
        assertEquals(listOf("#h"), texts(b.on(NavEvent.Faster(2000, 0))))
        assertEquals(0, b.view.faster)
        // 没有建议时再收起不发
        assertTrue(texts(b.on(NavEvent.Faster(3000, 0))).isEmpty())
        // 30 秒自动收起也清界面
        b.on(NavEvent.Faster(4000, 2))
        assertTrue("#h" in texts(b.tick(34_000)))
        assertEquals(0, b.view.faster)
    }

    @Test fun cruise() {
        val b = bridge()
        assertEquals(listOf("#z,1"), texts(b.on(NavEvent.Cruise(0, true))))
        assertTrue(b.isCruising && b.view.cruising && !b.isActive)
        b.on(NavEvent.Loc(0, at(0.0), 10f, 0f))
        // 巡航中电子眼、限速、安全提示照发
        val o = texts(b.on(NavEvent.Cameras(100, listOf(NavEvent.Cam(at(450.0), 2, 60, 450)))))
        assertTrue(o.any { it.startsWith("#c,") } && "#k,60,450" in o, o.toString())
        assertTrue(texts(b.on(NavEvent.Facilities(200, listOf(NavEvent.Cam(at(300.0), 21, 0, 300)), true))).any { it.startsWith("#c,") })
        // 节拍上推算测速牌距离；不发方向、行程
        val t = texts(b.tick(1100))
        assertTrue(t.any { it.startsWith("#k,60,") }, t.toString())
        assertTrue(t.none { it.startsWith("S,") || it.startsWith("#e") })
        // 重连补发
        val r = texts(b.resend())
        assertEquals("#z,1", r.first())
        assertTrue(r.any { it.startsWith("#c,") } && r.any { it.startsWith("#k,") })
        // 结束：#z,0 再 C，回到空
        assertEquals(listOf("#z,0", "C"), texts(b.on(NavEvent.Cruise(2000, false))))
        assertFalse(b.isCruising)
        assertTrue(b.resend().isEmpty())
    }

    @Test fun cruiseNotDuringNav() {
        val b = bridge()
        b.on(info(0))
        assertTrue(texts(b.on(NavEvent.Cruise(100, true))).isEmpty())
        assertFalse(b.isCruising)
    }

    @Test fun cruiseIdle() {
        val c = CruiseIdle()
        assertFalse(c.shouldStop(0))
        c.start(0)
        c.pos(0, at(0.0))
        // 在 50 米圈里晃 9 分钟
        c.pos(540_000, at(30.0))
        assertFalse(c.shouldStop(540_000))
        assertTrue(c.shouldStop(600_000))
        // 走出圈子重新算
        c.pos(600_000, at(200.0))
        assertFalse(c.shouldStop(1_199_000))
        assertTrue(c.shouldStop(1_200_000))
        // 一直没定位也退出
        val d = CruiseIdle(); d.start(0)
        assertTrue(d.shouldStop(600_000))
        d.stop()
        assertFalse(d.shouldStop(10_000_000))
    }

    @Test fun simPauseAndSpeed() {
        val s = NavSim.demo(10f)
        s.step(0)
        val a = (s.step(1000).first() as NavEvent.Loc)
        s.paused = true
        val p = s.step(5000).first() as NavEvent.Loc
        assertEquals(0f, p.speedMps)
        assertEquals(a.pos, p.pos)
        s.paused = false
        s.speedMps = 20f
        s.step(6000)
        // 暂停的 4 秒不走：6 秒时走了 10 + 20 = 30 米
        val info = s.step(6000).filterIsInstance<NavEvent.Info>().single()
        assertEquals(s.lengthM - 30, info.pathRemainM)
    }

    @Test fun voiceFocus() {
        var req = 0; var ab = 0
        val f = VoiceFocus({ req++; true }, { ab++ }, holdMs = 600, idleMs = 5000)
        assertTrue(f.warmup(0))
        f.start(0); f.end(1000)
        // 600 ms 内接着念：不还、不再要
        f.start(1300); f.end(2500)
        assertFalse(f.tick(2600))
        assertEquals(1, req); assertEquals(0, ab)
        assertTrue(f.tick(3100))
        assertEquals(1, ab)
        // 刚念完不用垫静音，空了 5 秒以上要垫
        assertFalse(f.warmup(4000))
        assertTrue(f.warmup(8000))
        // 没拿到焦点（通话中）：结束时也不还
        val g = VoiceFocus({ false }, { ab++ })
        g.start(0); g.end(100); g.tick(10_000)
        assertEquals(1, ab)
    }
}
