package io.github.pathgao.s3gate.core.map

import io.github.pathgao.s3gate.core.gate.proto.GateCodec
import io.github.pathgao.s3gate.core.gate.proto.GateIn
import java.util.zip.Inflater
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNull
import kotlin.test.assertTrue

class FullColorTest {
    // M01 像素导航的样式（同 test/vectors/s3ext.txt 那条）
    private val pixel = GateCodec.parse(
        "G,MS,25099,0,0,466,466,222,233,256,125,c8ecff,1a4578,88cc66,66bbee,c8ecff,ff3399,000000,90ccff,8,0,4,1"
    ) as GateIn.MapStyle

    @Test fun geoCoversMapAreaWithMargin() {
        val g = FullColor.geo(pixel)
        assertEquals(466 + 2 * FullColor.MARGIN, g.w)
        assertEquals(466 + 2 * FullColor.MARGIN, g.h)
        assertEquals(233 + FullColor.MARGIN, g.au)
        assertEquals(256 + FullColor.MARGIN, g.av)
        assertTrue(g.w * g.h <= FullColor.MAX_PX)
        // 上图下诱导：地图区只有上面 320 像素
        val split = pixel.copy(h = 320, carY = 250, clipR = 0)
        val s = FullColor.geo(split)
        assertEquals(320 + 2 * FullColor.MARGIN, s.h)
        assertEquals(250 + FullColor.MARGIN, s.av)
    }

    /** S2：C59 路口表盘（car_junction，地图区 466×324、车在 262）出 530×388，锚点在帧里、离下沿还有 94 像素 */
    @Test fun junctionAnchorInsideFrame() {
        val j = pixel.copy(h = 324, carY = 262, clipR = 0)
        val g = FullColor.geo(j)
        assertEquals(530, g.w); assertEquals(388, g.h)
        assertEquals(265, g.au); assertEquals(294, g.av)
        assertTrue(g.av < g.h - 64, "车后面至少留 64 像素")
    }

    @Test fun recolorKeepsAntialiasing() {
        val r = FullColor.Recolor(FullColor.keys(pixel, FullColor.spec("pixel")))
        assertEquals(0xC8ECFF, r.map(FullColor.Src.BLOCK))
        assertEquals(0x1A4578, r.map(0xC4D2DC))
        assertEquals(0x1A4578, r.map(0xD0DFE8))
        assertEquals(0x88CC66, r.map(FullColor.Src.GREEN))
        assertEquals(0xFF3399, r.map(FullColor.Src.ROUTE))
        // 街区和绿地的中间色 → 两种表盘色的中间
        val mid = r.map(0xCAF0C8)   // 约 EBF3FA 和 AAED95 的一半
        val (mr, mg, mb) = Triple(mid shr 16 and 0xFF, mid shr 8 and 0xFF, mid and 0xFF)
        assertTrue(mr in 0x98..0xB8 && mg in 0xD4..0xE4 && mb in 0x98..0xC8, "mid ${Integer.toHexString(mid)}")
        // 路线占位色和街区的过渡：落在路线色和街区色之间
        val e = r.map(0xF57AFC)
        assertTrue((e shr 16 and 0xFF) > 0xC8 && (e and 0xFF) > 0x99, "edge ${Integer.toHexString(e)}")
    }

    @Test fun darkmapBuildingsAreLighterThanGround() {
        val dark = pixel.copy(cols = listOf(0x2A3542, 0x4E5B6C, 0x2B4739, 0x1C3552))
        val sp = FullColor.spec("darkmap")
        assertEquals(45, sp.tilt)
        val r = FullColor.Recolor(FullColor.keys(dark, sp))
        val top = r.map(FullColor.Src.BLD_TOP[0]); val side = r.map(FullColor.Src.BLD_SIDE[1].first)
        assertTrue((top and 0xFF) > 0x42 && (side and 0xFF) < 0x42)
    }

    @Test fun quantizeAndPayloadRoundTrip() {
        val w = 50; val h = 40
        val px = IntArray(w * h) { if ((it % w) < 25) 0xC8ECFF else if (it % 7 == 0) 0x123456 else 0x1A4578 }
        val q = FullColor.quantize(px)
        assertEquals(3, q.pal.size)
        val g = FullColor.Geo(w, h, 25, 30)
        val p = FullColor.payload(FullColor.Meta(0x1234, 7, 1000, -2000, 30.25, 120.15, 359.96, 1150, 1600, 16.73f, 45, true, g), q)
        fun u16(o: Int) = (p[o].toInt() and 0xFF) or (p[o + 1].toInt() and 0xFF shl 8)
        fun i32(o: Int) = u16(o) or (u16(o + 2) shl 16)
        assertEquals(44, p[0].toInt())
        assertEquals(1, p[1].toInt())
        assertEquals(0x1234, u16(2)); assertEquals(7, u16(4)); assertEquals(1000, i32(6)); assertEquals(-2000, i32(10))
        assertEquals(302500000, i32(14))
        assertEquals(0, u16(22))   // 359.96° 四舍五入到 3600 → 0
        assertEquals(1150, u16(24)); assertEquals(1600, u16(26)); assertEquals(1673, u16(28))
        assertEquals(45, p[30].toInt()); assertEquals(1, p[31].toInt())
        assertEquals(w, u16(32)); assertEquals(h, u16(34)); assertEquals(25, u16(36)); assertEquals(30, u16(38)); assertEquals(3, u16(40))
        val inf = Inflater(true)
        inf.setInput(p, 44 + 6, p.size - 50)
        val out = ByteArray(w * h + 10)
        assertEquals(w * h, inf.inflate(out))
        assertTrue(inf.finished())
        for (i in 0 until w * h) assertEquals(q.idx[i], out[i])
        assertEquals((24 shl 11) or (58 shl 5) or 31, q.pal[q.idx[0].toInt()])   // C8ECFF 四舍五入到 565
    }

    @Test fun plannerTriggers() {
        val pl = FullColor.Planner(timerMs = 15_000)
        val sp = FullColor.spec("pixel")
        assertEquals(FullColor.Why.FIRST, pl.due(pixel, sp, 0, 0.0, 0.0, 0.0, 0))
        pl.sent(pixel, 0, 0.0, 0.0, 0.0, 0)
        assertNull(pl.due(pixel, sp, 0, 5.0, 5.0, 10.0, 4000))   // 3 秒转 10 度：按提前量外推也不到 15 度
        assertEquals(FullColor.Why.MOVED, pl.due(pixel, sp, 0, 0.0, pl.moveM(pixel, sp) + 1, 0.0, 4000))
        assertEquals(FullColor.Why.TURNED, pl.due(pixel, sp, 0, 0.0, 0.0, 344.0, 4000))   // 跨 0° 也按 16° 算
        assertEquals(FullColor.Why.ROUTE, pl.due(pixel, sp, 1, 0.0, 0.0, 0.0, 4000))
        assertEquals(FullColor.Why.STYLE, pl.due(pixel.copy(tok = 9), sp, 0, 0.0, 0.0, 0.0, 4000))
        assertEquals(FullColor.Why.TIMER, pl.due(pixel, sp, 0, 0.0, 0.0, 0.0, 15_000))
        // 倾斜视角阈值更紧
        val dk = FullColor.spec("darkmap")
        assertTrue(pl.moveM(pixel, dk) < pl.moveM(pixel, sp) && pl.turnDeg(dk) < pl.turnDeg(sp))
        pl.reset()
        assertEquals(FullColor.Why.FIRST, pl.due(pixel, sp, 0, 0.0, 0.0, 0.0, 1000))
    }

    @Test fun plannerUsesMeasuredLead() {
        val pl = FullColor.Planner()
        val sp = FullColor.spec("darkmap")
        val dark = pixel.copy(mPxX100 = 42)
        // 没实测：0.6 s 建图 + 20 KB ÷ 12 KB/s
        assertEquals(600 + 20_000 * 1000 / 12_000, pl.lead().toInt())
        pl.took(1_200, 800)
        assertEquals(2_000, pl.lead())
        pl.took(2_200, 800)   // 滑动平均：0.7 × 2000 + 0.3 × 3000
        assertEquals(2_300, pl.lead())
        // 60 km/h：新帧到达时车往前走了 16.7 × 2.3 ≈ 38 m，锚点放那儿
        assertEquals(38.3, pl.aheadM(16.67), 0.2)
        assertEquals(FullColor.Planner.MAX_AHEAD_M, pl.aheadM(100.0))
        pl.due(dark, sp, 0, 0.0, 0.0, 0.0, 0)
        pl.sent(dark, 0, 0.0, 0.0, 0.0, 0)
        val m = pl.moveM(dark, sp)
        // 只挪了一半阈值：停着不出帧，按 60 km/h 外推到达时已经超了，现在就出
        assertNull(pl.due(dark, sp, 0, 0.0, m / 2, 0.0, 1000, speedMps = 0.0))
        assertEquals(FullColor.Why.MOVED, pl.due(dark, sp, 0, 0.0, m / 2, 0.0, 1000, speedMps = 16.67))
    }

    @Test fun plannerPredictsTurning() {
        val pl = FullColor.Planner()
        val sp = FullColor.spec("darkmap")
        pl.took(1_500, 500)   // 提前量 2 s
        pl.due(pixel, sp, 0, 0.0, 0.0, 0.0, 0); pl.sent(pixel, 0, 0.0, 0.0, 0.0, 0)
        assertNull(pl.due(pixel, sp, 0, 0.0, 0.0, 3.0, 1000))   // 3 度/秒，平滑后 1.5 度/秒 × 2 s + 3 = 6 < 8
        // 持续 3 度/秒：平滑后 2.25 度/秒 × 2 s + 6 = 10.5 > 8，现在就出
        assertEquals(FullColor.Why.TURNED, pl.due(pixel, sp, 0, 0.0, 0.0, 6.0, 2000))
    }

    // ---- 楼块差分（A7）----

    private val w = 80; private val h = 60
    private fun plain() = IntArray(w * h) { i -> if (i / w in 28..33) 0xFFC4D2DC.toInt() else 0xFFEBF3FA.toInt() }

    /** 开楼块：一栋 20×14 的楼，楼顶 #DAE5EE、下面 5 行侧面 #BAC3CA、侧面左边一列较亮 #CCD6DE；加一个孤点和一条一像素宽的线 */
    private fun withBuildings(): IntArray {
        val p = plain()
        for (y in 5..18) for (x in 10..29) p[y * w + x] = 0xFFDAE5EE.toInt()
        for (y in 19..23) for (x in 10..29) p[y * w + x] = if (x == 10) 0xFFCCD6DE.toInt() else 0xFFBAC3CA.toInt()
        p[45 * w + 60] = 0xFF000000.toInt()
        for (x in 40..75) p[50 * w + x] = 0xFF808080.toInt()
        return p
    }

    @Test fun buildingMaskFromDifference() {
        val m = FullColor.Buildings.mask(plain(), withBuildings(), w, h)!!
        assertEquals(1, m.count)                    // 孤点和细线不算楼
        assertEquals(20 * 19, m.pixels)
        fun a(x: Int, y: Int) = m.alpha[y * w + x].toInt() and 0xFF
        fun d(x: Int, y: Int) = m.dark[y * w + x].toInt() and 0xFF
        assertEquals(255, a(15, 10)); assertEquals(0, d(15, 10))       // 楼顶
        assertEquals(255, a(20, 21)); assertTrue(d(20, 21) >= 240)     // 背光侧面（比楼顶暗约 15%）
        assertTrue(d(10, 21) in 100..200, "向光侧面 ${d(10, 21)}")      // 较亮的侧面混得少
        assertEquals(0, a(60, 45)); assertEquals(0, a(50, 50)); assertEquals(0, a(5, 40))
    }

    @Test fun buildingMaskRejectsUnrelatedShots() {
        val other = IntArray(w * h) { 0xFF102030.toInt() }
        assertNull(FullColor.Buildings.mask(plain(), other, w, h))
        // 两张一样：没有楼
        val m = FullColor.Buildings.mask(plain(), plain(), w, h)!!
        assertEquals(0, m.count)
    }

    @Test fun buildingPaintUsesDialColors() {
        val dark = pixel.copy(cols = listOf(0x2A3542, 0x4E5B6C, 0x2B4739, 0x1C3552))
        val sp = FullColor.spec("darkmap")
        val pl = plain(); val wb = withBuildings()
        val m = FullColor.Buildings.mask(pl, wb, w, h)!!
        val out = pl.copyOf()
        FullColor.Recolor(FullColor.keys(dark, sp, guessBuildings = false)).apply(out)
        FullColor.Buildings.paint(out, m, dark, sp)
        assertEquals(0x2A3542, out[40 * w + 5])                     // 地面照 G,MS
        val roof = out[10 * w + 15]; val side = out[21 * w + 20]
        assertTrue((roof and 0xFF) > 0x42, "楼顶比地面亮 ${Integer.toHexString(roof)}")
        assertTrue((side and 0xFF) < 0x42, "侧面比地面暗 ${Integer.toHexString(side)}")
        // 不猜楼的对照表里没有楼顶、楼侧的源色
        assertEquals(FullColor.keys(dark, sp).size - FullColor.Src.BLD_TOP.size - FullColor.Src.BLD_SIDE.size,
            FullColor.keys(dark, sp, guessBuildings = false).size)
    }

    // ---- fmt 2：4 位语义类别（A1 + A2）----

    @Test fun gtokIgnoresColors() {
        assertEquals(7351, FullColor.gtok(pixel))   // 同 test/vectors/s3ext.txt、固件 s3ext_mapstyle_gtok
        assertEquals(FullColor.gtok(pixel), FullColor.gtok(pixel.copy(tok = 1, cols = listOf(1, 2, 3, 4), route = 5, off = 6)))
        assertTrue(FullColor.gtok(pixel) != FullColor.gtok(pixel.copy(mPxX100 = 42)))
        assertTrue(FullColor.gtok(pixel) != FullColor.gtok(pixel.copy(routeW = 9)))
    }

    @Test fun pack4FollowsFirmwareTiles() {
        for ((w, h) in listOf(40 to 30, 17 to 1, 1 to 33, 33 to 17, 530 to 530)) {
            val cls = ByteArray(w * h) { ((it * 7 + it / w) % 16).toByte() }
            val p = FullColor.pack4(cls, w, h)
            assertEquals((w * h + 1) / 2, p.size)
            val seen = BooleanArray(w * h)
            for (v in 0 until h) for (u in 0 until w) {
                val o = FullColor.tileOff(w, h, u, v)
                assertTrue(!seen[o]); seen[o] = true
                assertEquals(cls[v * w + u].toInt(), (p[o shr 1].toInt() shr ((o and 1) * 4)) and 15)
            }
        }
        // 第二块（右边那块）从第 16 × 16 个像素开始；第二条带从 16 × w 开始
        assertEquals(256, FullColor.tileOff(40, 30, 16, 0))
        assertEquals(16 * 40, FullColor.tileOff(40, 30, 0, 16))
    }

    @Test fun payload4RoundTrip() {
        val w = 50; val h = 40
        val cls = ByteArray(w * h) { (if (it % w < 20) FullColor.Cls.GROUND else if (it % 9 == 0) FullColor.Cls.ROUTE else FullColor.Cls.ROAD).toByte() }
        val g = FullColor.Geo(w, h, 25, 30)
        val p = FullColor.payload4(FullColor.Meta(0x1234, 7, 1000, -2000, 30.25, 120.15, 10.0, 1150, 1600, 16.73f, 45, true, g), 0x4242, cls)
        fun u16(o: Int) = (p[o].toInt() and 0xFF) or (p[o + 1].toInt() and 0xFF shl 8)
        assertEquals(44, p[0].toInt()); assertEquals(2, p[1].toInt())
        assertEquals(0x4242, u16(2))           // tok 一栏是视角号
        assertEquals(16, u16(40))              // 颜色数一栏是类别数，后面不带调色板
        val inf = Inflater(true)
        inf.setInput(p, 44, p.size - 44)
        val out = ByteArray(w * h)
        assertEquals(w * h / 2, inf.inflate(out))
        assertTrue(inf.finished())
        assertTrue(FullColor.pack4(cls, w, h).contentEquals(out.copyOf(w * h / 2)))
    }

    @Test fun mixKeepsEdgeRatio() {
        val c = FullColor.ClassifyMix()
        val M = FullColor.Mix
        // 源色本身是纯色
        assertEquals(M.pure(FullColor.Cls.GROUND), c.map(FullColor.Src.BLOCK))
        assertEquals(M.pure(FullColor.Cls.ROUTE), c.map(FullColor.Src.ROUTE))
        // 街区和路线色正当中：两类各一半（以前只有地面–道路、地面–楼两对有过渡类，其余硬归一边）
        val half = c.map(mixRgb(FullColor.Src.BLOCK, FullColor.Src.ROUTE, 0.5f))
        assertEquals(setOf(FullColor.Cls.GROUND, FullColor.Cls.ROUTE), setOf(M.a(half), M.b(half)))
        assertEquals(M.Q / 2, M.q(half))
        // 四分之一：比例跟着走，a、b 顺序固定。用有楼块掩膜时的分法（不猜楼）：3/4 街区 + 1/4 道路正好和楼顶源色只差几级，猜楼时会认成楼顶
        val g = FullColor.ClassifyMix(guessBuildings = false)
        val q1 = g.map(mixRgb(FullColor.Src.BLOCK, FullColor.Src.ROADS[0], 0.25f))
        val q3 = g.map(mixRgb(FullColor.Src.ROADS[0], FullColor.Src.BLOCK, 0.75f))
        assertEquals(q1, q3)
        assertEquals(FullColor.Cls.GROUND, M.main(q1))
        // 同一种混法只有一个码
        assertEquals(M.of(3, 7, 4), M.of(7, 3, 12))
        assertEquals(M.pure(5), M.of(5, 9, 0)); assertEquals(M.pure(9), M.of(5, 9, 16))
    }

    private fun mixRgb(a: Int, b: Int, t: Float): Int {
        fun ch(s: Int) = Math.round((a shr s and 0xFF) + ((b shr s and 0xFF) - (a shr s and 0xFF)) * t)
        return (ch(16) shl 16) or (ch(8) shl 8) or ch(0)
    }

    @Test fun mixTableFitsAndCoarsens() {
        val M = FullColor.Mix
        // 少：照原样 16 级
        val few = IntArray(100) { M.of(0, 2, it % 16) }
        val t = FullColor.mixTable(few)
        assertEquals(16, t.table.size)
        for (i in few.indices) {
            val e = t.table[t.idx[i].toInt() and 0xFF]
            val m = few[i]
            assertEquals(M.a(m) or (M.b(m) shl 4), e and 0xFF)
            assertEquals(M.q(m) * 16, e shr 8)
        }
        // 多：16 类两两 × 15 级远超 256 种，分级减半直到放得下
        val many = IntArray(16 * 16 * 16) { M.of(it and 15, it shr 4 and 15, it shr 8) }
        val tm = FullColor.mixTable(many)
        assertTrue(tm.table.size <= 256)
        // 纯色一定还在、还是纯的
        for (c in 0 until 16) {
            val e = tm.table[tm.idx[M.pure(c)].toInt() and 0xFF]
            assertEquals(c or (c shl 4), e and 0xFF); assertEquals(0, e shr 8)
        }
    }

    @Test fun payload8RoundTrip() {
        val w = 50; val h = 40
        val M = FullColor.Mix
        val mix = IntArray(w * h) { if (it % w < 20) M.pure(FullColor.Cls.GROUND) else M.of(FullColor.Cls.GROUND, FullColor.Cls.ROAD, it % 7 + 1) }
        val t = FullColor.mixTable(mix)
        val g = FullColor.Geo(w, h, 25, 30)
        val p = FullColor.payload8(FullColor.Meta(0x1234, 7, 1000, -2000, 30.25, 120.15, 10.0, 1150, 1600, 16.73f, 45, true, g), 0x4242, t)
        fun u16(o: Int) = (p[o].toInt() and 0xFF) or (p[o + 1].toInt() and 0xFF shl 8)
        assertEquals(44, p[0].toInt()); assertEquals(3, p[1].toInt())
        assertEquals(0x4242, u16(2))
        assertEquals(t.table.size, u16(40))   // 颜色数一栏是混色表条数，表紧跟头
        for (i in t.table.indices) assertEquals(t.table[i], u16(44 + 2 * i))
        val z = 44 + 2 * t.table.size
        val inf = Inflater(true)
        inf.setInput(p, z, p.size - z)
        val out = ByteArray(w * h)
        assertEquals(w * h, inf.inflate(out))
        assertTrue(inf.finished())
        assertTrue(FullColor.pack8(t.idx, w, h).contentEquals(out))
        // 分块顺序同 pack4
        assertEquals(t.idx[17 * w + 3], out[FullColor.tileOff(w, h, 3, 17)])
    }

    @Test fun ringmapGetsBuildings() {
        assertEquals(FullColor.spec("lightmap"), FullColor.spec("ringmap"))
    }

    @Test fun classifySourceColors() {
        val c = FullColor.Classify()
        assertEquals(FullColor.Cls.GROUND, c.map(FullColor.Src.BLOCK))
        assertEquals(FullColor.Cls.ROAD, c.map(FullColor.Src.ROADS[0]))
        assertEquals(FullColor.Cls.ROAD_MINOR, c.map(FullColor.Src.ROADS[1]))
        assertEquals(FullColor.Cls.ROAD_MAIN, c.map(FullColor.Src.ROADS[2]))
        assertEquals(FullColor.Cls.GREEN, c.map(FullColor.Src.GREEN))
        assertEquals(FullColor.Cls.WATER, c.map(FullColor.Src.WATER))
        assertEquals(FullColor.Cls.ROUTE, c.map(FullColor.Src.ROUTE))
        assertEquals(FullColor.Cls.ROUTE_EDGE, c.map(FullColor.Src.EDGE))
        assertEquals(FullColor.Cls.PASSED, c.map(FullColor.Src.PASSED))
        assertEquals(FullColor.Cls.ROOF, c.map(FullColor.Src.BLD_TOP[0]))
        assertEquals(FullColor.Cls.ROOF_SP, c.map(FullColor.Src.BLD_TOP[1]))
        assertEquals(FullColor.Cls.SIDE_DARK, c.map(FullColor.Src.BLD_SIDE[1].first))
        // 街区和道路正当中的抗锯齿像素：路边过渡（有楼块掩膜时的分类器，不猜楼）
        val nb = FullColor.Classify(guessBuildings = false)
        assertEquals(FullColor.Cls.ROAD_EDGE, nb.map(0xD8E3EB))   // EBF3FA 和 C4D2DC 的一半
        // 偏道路那头的：道路
        assertEquals(FullColor.Cls.ROAD, nb.map(0xC9D6E0))
        // 街区和绿地之间：离哪头近归哪类，不另设过渡
        assertEquals(FullColor.Cls.GREEN, nb.map(0xB5EEA3))
        // 有楼块掩膜时不猜楼：楼的源色不会分成楼的类别（楼由掩膜标）
        assertTrue(!FullColor.Cls.isBuilding(nb.map(FullColor.Src.BLD_TOP[0])))
    }

    @Test fun maskBecomesBuildingClasses() {
        val pl = plain(); val wb = withBuildings()
        val m = FullColor.Buildings.mask(pl, wb, w, h)!!
        val cls = FullColor.Classify(guessBuildings = false).apply(pl)
        FullColor.paintCls(cls, m, wb)
        assertEquals(FullColor.Cls.GROUND, cls[40 * w + 5].toInt())
        assertEquals(FullColor.Cls.ROAD, cls[30 * w + 5].toInt())
        assertEquals(FullColor.Cls.ROOF, cls[10 * w + 15].toInt())
        assertEquals(FullColor.Cls.SIDE_DARK, cls[21 * w + 20].toInt())    // 背光侧面
        assertTrue(cls[21 * w + 10].toInt() in FullColor.Cls.SIDE_LIT..FullColor.Cls.SIDE_MID, "向光侧面 ${cls[21 * w + 10]}")
        // 特殊楼（粉色楼顶）
        val pink = wb.copyOf().also { for (y in 5..18) for (x in 10..29) it[y * w + x] = 0xFFEEDEE5.toInt() }
        val m2 = FullColor.Buildings.mask(pl, pink, w, h)!!
        val c2 = FullColor.Classify(guessBuildings = false).apply(pl)
        FullColor.paintCls(c2, m2, pink)
        assertEquals(FullColor.Cls.ROOF_SP, c2[10 * w + 15].toInt())
    }
}
