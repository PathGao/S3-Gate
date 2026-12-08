package io.github.pathgao.s3gate.nav

import io.github.pathgao.s3gate.core.gate.bulk.Bulk
import io.github.pathgao.s3gate.core.geo.PosFrame
import io.github.pathgao.s3gate.core.nav.LatLon
import java.nio.file.Files
import kotlin.math.PI
import kotlin.math.hypot
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** A10：预测出界、路线预取节点、缓存淘汰、链路测速；A6：截图校验 */
class MapLeadTest {
    // ---- 预测出界 ----

    @Test fun exitDueUsesLeadTimesSpeed() {
        val lim = 178.0
        // 停着：只看现在
        assertFalse(MapLead.exitDue(0.0, 170.0, 0.0, 0.0, 5.0, lim))
        assertTrue(MapLead.exitDue(0.0, 178.0, 0.0, 0.0, 5.0, lim))
        // 往北 60 km/h，提前量 3 s：50 m 后到达，现在在 130 m 处就该换
        assertTrue(MapLead.exitDue(0.0, 130.0, 0.0, 16.67, 3.0, lim))
        assertFalse(MapLead.exitDue(0.0, 120.0, 0.0, 16.67, 3.0, lim))
        // 往南开、车在北边：越来越回到中间，不换
        assertFalse(MapLead.exitDue(0.0, 170.0, PI, 16.67, 3.0, lim))
        // 图是正方形：斜着走按东西、南北分开比（切比雪夫距离）
        assertFalse(MapLead.exitDue(150.0, 150.0, 0.0, 0.0, 0.0, lim))
        // 视野比半边长还大：永远要换
        assertTrue(MapLead.exitDue(0.0, 0.0, 0.0, 0.0, 0.0, -1.0))
    }

    @Test fun secondsLeftBeforeSwap() {
        // 往东 10 m/s，离东边界 178 − 78 = 100 m，提前量 2 s：还能撑 10 − 2 = 8 s
        assertEquals(8.0, MapLead.secondsLeft(78.0, 0.0, PI / 2, 10.0, 2.0, 178.0), 1e-6)
        assertEquals(0.0, MapLead.secondsLeft(170.0, 0.0, PI / 2, 10.0, 2.0, 178.0))
        assertEquals(Double.POSITIVE_INFINITY, MapLead.secondsLeft(0.0, 0.0, 0.0, 0.0, 2.0, 178.0))
    }

    // ---- 路线预取节点 ----

    /** 从杭州一点往东 [east] 米、再往北 [north] 米的折线 */
    private val o = LatLon(30.25, 120.15)
    private fun at(e: Double, n: Double) = Local.ahead(Local.ahead(o, PI / 2, e), 0.0, n)

    @Test fun routeNodesEveryStep() {
        val r = RoutePlan(listOf(at(0.0, 0.0), at(1000.0, 0.0), at(1000.0, 800.0)))
        assertEquals(1800.0, r.length, 1.0)
        // 0, 350, …, 1750 共 6 个，再加终点
        assertEquals(7, r.nodes.size)
        for (i in 1 until r.nodes.size - 1) {
            val (dx, dy) = Local.offsetM(r.nodes[i - 1], r.nodes[i])
            assertTrue(hypot(dx, dy) <= RoutePlan.STEP_M + 1, "节点 $i 间隔 ${hypot(dx, dy)}")
        }
        // 第 4 个节点（里程 1050）在拐过弯往北 50 m
        val (e, n) = Local.offsetM(o, r.nodes[3])
        assertEquals(1000.0, e, 1.0); assertEquals(50.0, n, 1.0)
        // 节点间隔不超过「图能用的范围」的两倍，相邻两个节点之间总有一张能用
        assertTrue(RoutePlan.STEP_M <= 2 * (MapFeeder.SIZE / 2.0 * 1.03 - MapFeeder.VIEW_M - MapFeeder.SAFETY_M))
    }

    @Test fun routeTargetsLookAhead() {
        val r = RoutePlan(listOf(at(0.0, 0.0), at(3000.0, 0.0)))
        // 里程 400：要的是 350（车附近）到 1200（前方 800 m）之间的节点
        assertEquals(listOf(1, 2, 3), r.targets(400.0))
        assertEquals(listOf(0, 1, 2), r.targets(0.0))
        // 终点附近：只剩最后几个
        assertEquals(listOf(8, 9), r.targets(2950.0))
    }

    @Test fun routeProgressFollowsCar() {
        val r = RoutePlan(listOf(at(0.0, 0.0), at(1000.0, 0.0), at(1000.0, 1000.0), at(0.0, 1000.0), at(0.0, 20.0)))
        // 路线首尾挨着（起点往北 20 m 就是终点）：从起点出发不会认成快到终点
        assertEquals(0.0, r.progress(at(0.0, 5.0), 0.0), 1.0)
        assertEquals(1500.0, r.progress(at(1010.0, 500.0), 1400.0), 1.0)
        // 上次里程 100、车在最后一段上（3 km 窗口以内）：认到最后一段
        assertEquals(3480.0, r.progress(at(0.0, 520.0), 100.0), 1.0)
        // 窗口里的段都离车 300 m 以上：全线重找
        val far = RoutePlan(listOf(at(0.0, 0.0), at(5000.0, 0.0), at(5000.0, 2000.0)))
        assertEquals(6000.0, far.progress(at(5000.0, 1000.0), 100.0), 1.0)
    }

    // ---- 缓存 ----

    private fun tile(e: Double, n: Double, size: Int, frame: Int = 7) =
        TileCache.Tile(at(e, n), 1.03, 100, 100, frame, Bulk.raster(frame, 0, 0, 100, 100, 1030, ByteArray(100 * 100) { (it % size).toByte() }))

    @Test fun cacheEvictsLeastRecentlyUsed() {
        val dir = Files.createTempDirectory("tiles").toFile()
        var now = 1_000_000L
        val big = tile(0.0, 0.0, 3).payload.size.toLong() + 100   // 加文件头
        val c = TileCache(dir, big * 3 + 10) { now }
        c.put(tile(0.0, 0.0, 3)); now += 1000
        c.put(tile(400.0, 0.0, 3)); now += 1000
        c.put(tile(800.0, 0.0, 3)); now += 1000
        assertEquals(3, c.size)
        // 用一下最早那张，再放第四张：挤掉的是最久没用的（400 那张）
        assertEquals(1, c.near(at(0.0, 0.0), 10.0).size); now += 1000
        c.put(tile(1200.0, 0.0, 3))
        assertEquals(3, c.size)
        assertTrue(c.has(at(0.0, 0.0))); assertFalse(c.has(at(400.0, 0.0))); assertTrue(c.has(at(1200.0, 0.0)))
        assertTrue(c.bytes <= big * 3 + 10)
        // 重新打开：从文件里读回索引
        val c2 = TileCache(dir, big * 3 + 10) { now }
        assertEquals(3, c2.size)
        // 过期的删掉
        now += TileCache.MAX_AGE_MS + 1
        c2.trim()
        assertEquals(0, c2.size)
        dir.deleteRecursively()
    }

    @Test fun cacheNearAndFramePatch() {
        val dir = Files.createTempDirectory("tiles").toFile()
        val c = TileCache(dir, 1L shl 30)
        c.put(tile(0.0, 0.0, 4))
        assertEquals(1, c.near(at(170.0, -170.0), 178.0).size)
        assertEquals(0, c.near(at(190.0, 0.0), 178.0).size)
        val t = c.near(at(0.0, 0.0), 1.0).single()
        // 同一坐标系原样发；换了坐标系只改头里的坐标系号、左上角，像素一样
        val f = PosFrame(30.25, 120.15)
        val same = TileCache.Tile(t.center, t.mpp, t.w, t.h, f.id, t.payload)
        assertContentEquals(t.payload, same.forFrame(f))
        val p = t.forFrame(f)
        fun u16(o: Int) = (p[o].toInt() and 0xFF) or (p[o + 1].toInt() and 0xFF shl 8)
        fun i32(o: Int) = u16(o) or (u16(o + 2) shl 16)
        assertEquals(f.id, u16(0))
        val (cx, cy) = f.project(t.center.lat, t.center.lon)
        assertEquals(Math.round(cx / 10.0 - 50 * 1.03).toInt(), i32(2))
        assertEquals(Math.round(cy / 10.0 + 50 * 1.03).toInt(), i32(6))
        assertContentEquals(t.payload.copyOfRange(10, t.payload.size), p.copyOfRange(10, p.size))
        dir.deleteRecursively()
    }

    // ---- 链路测速 ----

    @Test fun linkRateFromAcks() {
        val l = LinkRate()
        assertEquals(12_000.0, l.rate)
        assertEquals(1_000.0, l.ms(12_000.0))
        l.start(5, 1, 30_000, 0, queueIdle = true)
        l.ack(5, 1, 1_000)
        assertEquals(30_000.0, l.rate)
        // 排队时进来的那份不算（等待时间不是传输）
        l.start(3, 2, 40_000, 2_000, queueIdle = false)
        l.ack(3, 2, 12_000)
        assertEquals(30_000.0, l.rate)
        // 没登记过的确认、太小的不算
        l.ack(5, 9, 20_000)
        l.start(5, 3, 500, 20_000, queueIdle = true); l.ack(5, 3, 20_100)
        assertEquals(30_000.0, l.rate)
        l.start(5, 4, 20_000, 30_000, queueIdle = true); l.ack(5, 4, 32_000)
        assertEquals(30_000 * 0.7 + 10_000 * 0.3, l.rate, 1e-6)
    }

    // ---- 截图校验（A6），合成的截图 ----

    private val block = 0xFFEBF3FA.toInt()
    private fun shot(w: Int, h: Int) = IntArray(w * h) { i -> if ((i % w) in 40..47 || (i / w) in 60..65) 0xFFC4D2DC.toInt() else block }

    @Test fun pixelsAcceptsNormalMap() {
        assertNull(ShotCheck.pixels(shot(256, 192), 256, 192))
    }

    @Test fun pixelsRejectsTransparent() {
        val p = shot(256, 192)
        p[100 * 256 + 100] = 0x00000000
        assertEquals("透明像素", ShotCheck.pixels(p, 256, 192))
        p[100 * 256 + 100] = 0x30EBF3FA   // 很透明也不行
        assertEquals("透明像素", ShotCheck.pixels(p, 256, 192))
        p[100 * 256 + 100] = 0xC4EBF3FA.toInt()   // 倾斜视角的雾、混合：alpha 96 以上算画了
        assertNull(ShotCheck.pixels(p, 256, 192))
    }

    @Test fun pixelsRejectsBlankTiles() {
        val w = 256; val h = 192
        val p = shot(w, h)
        // 右下一块 64×64 是没加载的灰底（不是样式里的颜色）：4 格 / 48 格 > 3%
        for (y in 128 until 192) for (x in 192 until 256) p[y * w + x] = 0xFFF2F2F2.toInt()
        assertEquals("瓦片没加载", ShotCheck.pixels(p, w, h))
        // 同样大小的一片水面是正常的
        for (y in 128 until 192) for (x in 192 until 256) p[y * w + x] = 0xFF82DCFA.toInt()
        assertNull(ShotCheck.pixels(p, w, h))
        // 不在样式表里、但带颜色的大片（16 级以下的水面 #80DFFF）也正常
        for (y in 128 until 192) for (x in 192 until 256) p[y * w + x] = 0xFF80DFFF.toInt()
        assertNull(ShotCheck.pixels(p, w, h))
    }

    @Test fun flatCornersMatchRotation() {
        // 车头朝北：左上角在西北
        val n = ShotCheck.flatCorners(101, 201, 50, 100, 1.0, 0.0)
        assertEquals(-50.0, n[0].first, 1e-9); assertEquals(100.0, n[0].second, 1e-9)
        assertEquals(50.0, n[3].first, 1e-9); assertEquals(-100.0, n[3].second, 1e-9)
        // 车头朝东：屏幕上方是东，左上角在东北
        val e = ShotCheck.flatCorners(101, 201, 50, 100, 1.0, 90.0)
        assertEquals(100.0, e[0].first, 1e-9); assertEquals(50.0, e[0].second, 1e-9)
        // 偏差：一个角差 3–4–5
        val moved = n.toMutableList().also { it[2] = it[2].first + 3 to it[2].second + 4 }
        assertEquals(5.0, ShotCheck.cornerErrM(n, moved), 1e-9)
        assertEquals(0.0, ShotCheck.angleDiff(359.8, -0.2), 1e-9)
    }

    @Test fun metersPerDegree() {
        val (kLat, kLon) = ShotCheck.mPerDeg(30.0)
        assertEquals(110_852.0, kLat, 2.0)
        assertEquals(96_486.0, kLon, 2.0)
    }
}
