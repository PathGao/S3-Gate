package io.github.pathgao.s3gate.core.map

import io.github.pathgao.s3gate.core.gate.bulk.Bulk
import io.github.pathgao.s3gate.core.geo.Gcj
import io.github.pathgao.s3gate.core.geo.PosFrame
import io.github.pathgao.s3gate.core.geo.haversineM
import io.github.pathgao.s3gate.core.nav.LatLon
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertTrue

class MapPushTest {
    @Test fun gcjRoundTrip() {
        // 杭州：GCJ 相对 WGS 偏几百米；反解回来误差 < 1 厘米
        val (gLat, gLon) = Gcj.fromWgs(30.2465, 120.1555)
        val off = haversineM(30.2465, 120.1555, gLat, gLon)
        assertTrue(off in 300.0..700.0, "偏移 $off 米")
        val (wLat, wLon) = Gcj.toWgs(gLat, gLon)
        assertTrue(haversineM(30.2465, 120.1555, wLat, wLon) < 0.01)
        // 境外不偏
        assertEquals(48.85 to 2.35, Gcj.fromWgs(48.85, 2.35))
    }

    @Test fun classifyAmapColors() {
        assertEquals(Bulk.Px.ROAD, MapPush.classify(0xFFFFFFFF.toInt()))
        assertEquals(Bulk.Px.ROAD, MapPush.classify(0xFFFFD27A.toInt()))   // 主干道黄
        assertEquals(Bulk.Px.WATER, MapPush.classify(0xFF9FCDFF.toInt()))
        assertEquals(Bulk.Px.GREEN, MapPush.classify(0xFFC8E6B4.toInt()))
        assertEquals(Bulk.Px.BLOCK, MapPush.classify(0xFFF2F0EB.toInt()))  // 米灰底色
        // 高德 11.3 默认样式（B6 模拟器原图取样）
        assertEquals(Bulk.Px.WATER, MapPush.classify(0xFF80DFFF.toInt()))
        assertEquals(Bulk.Px.GREEN, MapPush.classify(0xFFAAED95.toInt()))
        assertEquals(Bulk.Px.BLOCK, MapPush.classify(0xFFE9F1F7.toInt()))  // 浅蓝灰底色不是水
        assertEquals(Bulk.Px.BLOCK, MapPush.classify(0xFFD7EDFC.toInt()))
        assertEquals(Bulk.Px.ROAD, MapPush.classify(0xFFD0DDE9.toInt()))   // 灰蓝普通道路
        assertEquals(Bulk.Px.ROAD, MapPush.classify(0xFFC2D0D9.toInt()))
        // 控制台自定义样式「我的地图样式_1」（普通地图，模拟器取样）：水、绿地、街区、两级道路
        assertEquals(Bulk.Px.WATER, MapPush.classify(0xFF82DCFA.toInt()))
        assertEquals(Bulk.Px.BLOCK, MapPush.classify(0xFFEBF3FA.toInt()))
        assertEquals(Bulk.Px.ROAD, MapPush.classify(0xFFC4D2DC.toInt()))
        assertEquals(Bulk.Px.ROAD, MapPush.classify(0xFFD2E1E9.toInt()))
        for (c in listOf(0xFF82DCFA, 0xFFEBF3FA, 0xFFC4D2DC, 0xFFD2E1E9, 0xFFAAED95)) assertEquals(false, MapPush.isLabel(c.toInt()))
    }

    @Test fun labelColors() {
        // 导航样式（MAP_TYPE_NAVI）取样：深色字、灰紫图标底、浅色字算字；街区、道路、绿地、水面不算
        for (c in listOf(0xFF5F6C92, 0xFF6A7EA3, 0xFFACB8D5, 0xFF926B62, 0xFF26B609, 0xFFEF545D, 0xFFF58C8E, 0xFF1E8CE6))
            assertTrue(MapPush.isLabel(c.toInt()), "%08X".format(c))
        for (c in listOf(0xFFDFEBF7, 0xFFABC2D2, 0xFFC7D9E9, 0xFFD5E9E6, 0xFFADDCF4, 0xFF80DFFF, 0xFFAAED95, 0xFFFFD27A))
            assertTrue(!MapPush.isLabel(c.toInt()), "%08X".format(c))
        assertEquals(Bulk.Px.GREEN, MapPush.classify(0xFFD5E9E6.toInt()))   // 导航样式的灰绿
        assertEquals(Bulk.Px.WATER, MapPush.classify(0xFFADDCF4.toInt()))
        assertEquals(Bulk.Px.BLOCK, MapPush.classify(0xFFDFEBF7.toInt()))
        assertEquals(Bulk.Px.ROAD, MapPush.classify(0xFFABC2D2.toInt()))
    }

    @Test fun dropLabelsBridgesRoadsAndFillsBlocks() {
        // 120×60 街区，第 30–33 行一条横路。路上压一个深色字（x 40–46），路旁街区里一个字加白边
        val w = 120; val h = 60
        val argb = IntArray(w * h) { if (it / w in 30..33) 0xFFC7D9E9.toInt() else 0xFFDFEBF7.toInt() }
        for (y in 28..35) for (x in 40..46) argb[y * w + x] = 0xFF5F6C92.toInt()
        for (y in 8..12) for (x in 88..92) argb[y * w + x] = 0xFF5F6C92.toInt()
        for (y in 8..12) argb[y * w + 93] = 0xFFFFFFFF.toInt()
        val px = ByteArray(w * h) { MapPush.classify(argb[it]).toByte() }
        MapPush.dropLabels(argb, w, h, px)
        for (y in 30..33) for (x in 36..50) assertEquals(Bulk.Px.ROAD, px[y * w + x].toInt(), "($x,$y) 路被字盖住要接上")
        assertEquals(Bulk.Px.BLOCK, px[28 * w + 43].toInt())   // 字在路外的部分填街区，路不变宽
        assertEquals(Bulk.Px.BLOCK, px[10 * w + 90].toInt())
        assertEquals(Bulk.Px.BLOCK, px[10 * w + 93].toInt())   // 字旁的白边不留成道路
        assertEquals(Bulk.Px.ROAD, px[31 * w + 100].toInt())
    }

    @Test fun denoiseDropsSpecksKeepsRoads() {
        val w = 80; val h = 80
        val px = ByteArray(w * h)
        for (y in 0 until h) for (x in 30..33) px[y * w + x] = Bulk.Px.ROAD.toByte()   // 4 像素宽的路
        for (y in 10..13) for (x in 10..13) px[y * w + x] = Bulk.Px.ROAD.toByte()      // 16 像素的碎点
        px[50 * w + 60] = Bulk.Px.WATER.toByte()
        for (x in 50..70) px[70 * w + x] = Bulk.Px.ROAD.toByte()                        // 一像素宽的细线
        MapPush.denoise(px, w, h)
        assertEquals(Bulk.Px.ROAD, px[40 * w + 31].toInt())
        assertEquals(Bulk.Px.BLOCK, px[11 * w + 11].toInt())
        assertEquals(Bulk.Px.BLOCK, px[50 * w + 60].toInt())
        assertEquals(Bulk.Px.BLOCK, px[70 * w + 60].toInt())
    }

    @Test fun rasterGeometry() {
        val c = LatLon(30.2465, 120.1555)
        val f = PosFrame(c.lat, c.lon)
        val w = 40; val h = 30
        val argb = IntArray(w * h) { if (it % w in 18..21) 0xFFFFFFFF.toInt() else 0xFFF2F0EB.toInt() }   // 4 像素宽的路，去噪不会抹掉
        val p = MapPush.raster(f, c, 2.0, w, h, argb)
        fun i32(o: Int) = (p[o].toInt() and 0xFF) or (p[o + 1].toInt() and 0xFF shl 8) or (p[o + 2].toInt() and 0xFF shl 16) or (p[o + 3].toInt() shl 24)
        val (cx, cy) = f.project(c.lat, c.lon)
        assertEquals((cx / 10.0 - 40).toInt(), i32(2), 1.toString())
        assertEquals(Math.round(cy / 10.0 + 30).toInt(), i32(6))
        val px = assertNotNull(Bulk.unRle(p, 16, w * h))
        assertEquals(Bulk.Px.ROAD, px[20].toInt()); assertEquals(Bulk.Px.BLOCK, px[0].toInt())
    }

    @Test fun routeWithLights() {
        val f = PosFrame(30.2465, 120.1555)
        val pts = listOf(LatLon(30.2465, 120.1555), LatLon(30.2528, 120.1555), LatLon(30.2528, 120.1648))
        val p = assertNotNull(MapPush.route(f, pts, listOf(LatLon(30.2527, 120.1555), LatLon(31.0, 121.0))))
        // 头：坐标系 2 + 起点 8 + 点数 2 + 2 段 × 4 + 红绿灯数 2 + 1 个 × 11（远的那个丢掉）
        assertEquals(2 + 8 + 2 + 8 + 2 + 11, p.size)
    }
}
