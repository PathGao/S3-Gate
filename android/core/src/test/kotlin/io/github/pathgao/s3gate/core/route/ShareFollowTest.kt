package io.github.pathgao.s3gate.core.route

import io.github.pathgao.s3gate.core.gate.bulk.Bulk
import io.github.pathgao.s3gate.core.geo.PosFrame
import io.github.pathgao.s3gate.core.map.MapPush
import io.github.pathgao.s3gate.core.nav.LatLon
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class ShareFollowTest {
    // 杭州附近一条 L 形路线：先向东 20 km（纬度不变），再向北 10 km
    private val lat0 = 30.25; private val lon0 = 120.0
    private val kx = Math.cos(lat0 * Math.PI / 180) * 111_320.0
    private fun at(eastM: Double, northM: Double) = LatLon(lat0 + northM / RouteLine.KY, lon0 + eastM / kx)
    private val pts = (0..200).map { at(it * 100.0, 0.0) } + (1..100).map { at(20_000.0, it * 100.0) }
    /** 两条路：东西向 0..200，南北向 200..300 */
    private val roads = listOf(OriginalRoute.Road("东西路", 0, 200), OriginalRoute.Road("南北路", 200, 300))
    private val route = OriginalRoute(pts, roads)

    @Test fun lineGeometry() {
        val l = RouteLine(pts)
        assertEquals(30_000.0, l.length, 30.0)
        val h = assertNotNull(l.nearest(at(5_000.0, 80.0)))
        assertEquals(5_000.0, h.along, 5.0)
        assertEquals(80.0, h.off, 2.0)
        val p = l.pointAt(25_000.0)
        assertEquals(20_000.0, (p.lon - lon0) * kx, 5.0)
        assertEquals(5_000.0, (p.lat - lat0) * RouteLine.KY, 5.0)
    }

    @Test fun viasOnRoadsLongRoadGetsMore() {
        val l = RouteLine(pts)
        val v = ShareFollow.pickVias(l, roads, 0.0)
        // 东西路 20 km → 4 个（每 6 km 多一个），南北路 10 km → 2 个
        assertEquals(6, v.size)
        v.forEach { assertTrue(l.nearest(it)!!.off < 1.0) }
        // 按路程排好
        val a = v.map { l.nearest(it)!!.along }
        assertEquals(a.sorted(), a)
    }

    @Test fun viasCappedAndSpread() {
        val l = RouteLine(pts)
        val v = ShareFollow.pickVias(l, roads, 0.0, max = 3)
        assertEquals(3, v.size)
        val a = v.map { l.nearest(it)!!.along }
        // 大致在 1/4、1/2、3/4 附近
        assertTrue(a[0] < 10_000 && a[1] in 10_000.0..20_000.0 && a[2] > 20_000, "$a")
    }

    @Test fun viasSkipNearEnds() {
        val l = RouteLine(pts)
        assertTrue(ShareFollow.pickVias(l, roads, 29_800.0).isEmpty())
        val v = ShareFollow.pickVias(l, roads, 24_000.0)
        assertTrue(v.all { l.nearest(it)!!.along > 24_300 })
    }

    @Test fun viasWithoutRoadInfo() {
        val l = RouteLine(pts)
        val v = ShareFollow.pickVias(l, emptyList(), 0.0)
        assertTrue(v.size in 2..ShareFollow.MAX_VIA)
    }

    @Test fun trackerOnlyMovesForwardAndNear() {
        val t = ShareFollow.Tracker(route, at(0.0, 0.0))
        t.onFix(at(2_000.0, 10.0)); assertEquals(2_000.0, t.progress, 5.0)
        t.onFix(at(1_000.0, 10.0)); assertEquals(2_000.0, t.progress, 5.0)      // 不退
        t.onFix(at(3_000.0, 500.0)); assertEquals(2_000.0, t.progress, 5.0)     // 离太远不算
        t.onFix(at(20_000.0, 6_000.0)); assertEquals(2_000.0, t.progress, 5.0)  // 一下跳太远不算
    }

    @Test fun yawRejoinsAheadNotBehind() {
        val t = ShareFollow.Tracker(route)
        t.onFix(at(8_000.0, 0.0))
        // 偏航到原路线北边 400 米、离起点那段也不远：回归点只在进度以后找
        val back = t.rejoin(at(8_500.0, 400.0))
        assertTrue(back >= 8_000 - ShareFollow.Tracker.BACK_M, "回归点 $back")
        val vias = t.viasAhead(at(8_500.0, 400.0))
        assertTrue(vias.isNotEmpty())
        assertTrue(vias.all { t.line.nearest(it)!!.along > back })
    }

    @Test fun matchRatio() {
        val l = RouteLine(pts)
        assertEquals(100, ShareFollow.match(l, pts).percent)
        // SDK 只走了前一半，后一半另走一条离得远的
        val half = pts.take(101) + listOf(at(10_000.0, -2_000.0), at(20_000.0, -2_000.0), at(22_000.0, 10_000.0))
        val m = ShareFollow.match(l, half)
        assertTrue(m.percent in 30..40, "${m.percent}")
        assertTrue(m.offM in 18_000..22_000, "${m.offM}")
        assertEquals(0, ShareFollow.match(l, listOf(pts[0])).percent)
    }

    @Test fun ghostPayload() {
        val f = PosFrame(lat0, lon0)
        val p = assertNotNull(MapPush.ghost(f, pts))
        assertTrue(p.size <= Bulk.LIMIT[Bulk.TYPE_GHOST]!!)
        val n = (p[10].toInt() and 0xFF) or ((p[11].toInt() and 0xFF) shl 8)
        // L 形抽稀后只剩 3 点；没有红绿灯段
        assertEquals(3, n)
        assertEquals(12 + 4 * (n - 1), p.size)
        assertEquals(f.id, (p[0].toInt() and 0xFF) or ((p[1].toInt() and 0xFF) shl 8))
        assertNull(MapPush.ghost(f, pts.take(1)))
        // 很多点的弯路也压到上限以内
        val wiggly = (0 until 30_000).map { at(it * 3.0, if (it % 2 == 0) 0.0 else 40.0) }
        val w = assertNotNull(MapPush.ghost(f, wiggly))
        assertTrue(w.size <= Bulk.LIMIT[Bulk.TYPE_GHOST]!!)
        assertTrue(Bulk.split(Bulk.TYPE_GHOST, 1, w, 247) != null)
    }
}
