package io.github.pathgao.s3gate.core.route

import io.github.pathgao.s3gate.core.gate.bulk.Bulk
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.geo.PosFrame
import io.github.pathgao.s3gate.core.map.MapPush
import io.github.pathgao.s3gate.core.nav.LatLon
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** G16 原路线解析。样例 JSON 是按字段结构手写的，坐标、名字都是编的，没联网 */
class AmapWebRouteTest {
    private val trip = SharedTrip(NamedPt("A", 30.25, 120.16), NamedPt("B", 30.24, 120.10), mode = Mode.CAR, pathIdx = 1, shareParam = "SP+/=abc")

    @Test fun urls() {
        val car = assertNotNull(AmapWebRoute.url(trip, "u1"))
        assertTrue(car.startsWith("https://m.amap.com/service/navigation/driving.json?origin=120.16,30.25&destination=120.1,30.24"), car)
        assertTrue("shareParam=SP%2B%2F%3Dabc" in car && "uuid=u1" in car && "key=" !in car)
        assertTrue(AmapWebRoute.url(trip.copy(mode = Mode.MOTO), "u")!!.contains("/navigation/motor?shareParam="))
        assertTrue(AmapWebRoute.url(trip.copy(mode = Mode.BIKE), "u")!!.contains("ride.json?") )
        assertNull(AmapWebRoute.url(trip.copy(shareParam = null), "u"))
        assertNull(AmapWebRoute.url(trip.copy(elebike = true, mode = Mode.BIKE), "u"))
        assertNull(AmapWebRoute.url(trip.copy(from = null), "u"))
    }

    @Test fun carPicksSharedPathAndRoads() {
        val body = """{"code":1,"path_list":[
          {"path":[{"name":"错的","segments":[{"coor":[[1,1],[2,2]]}]}]},
          {"distance":5600,"drivetime":900,"traffic_lights":3,"path":[
             {"name":"北山街","length":1000,"segments":[{"coor":[[120.160,30.250],[120.150,30.250]]},{"coor":[[120.150,30.250],[120.140,30.251]]}]},
             {"name":"灵隐路","length":2000,"segments":[{"coor":[[120.140,30.251],[120.100,30.240]]}]}]}]}"""
        val r = AmapWebRoute.parse(Mode.CAR, body, 1).getOrThrow()
        assertEquals(4, r.pts.size)
        assertEquals(listOf("北山街", "灵隐路"), r.roads.map { it.name })
        assertEquals(OriginalRoute.Road("北山街", 0, 2), r.roads[0])
        assertEquals(OriginalRoute.Road("灵隐路", 2, 3), r.roads[1])
        assertEquals(5600, r.lengthM); assertEquals(900, r.timeS); assertEquals(3, r.lights)
    }

    @Test fun carFallsBackToOneRoute() {
        val body = """{"code":"1","path_list":[{"oneRoute":[[120.16,30.25],[120.13,30.25],[120.10,30.24]]}]}"""
        val r = AmapWebRoute.parse(Mode.CAR, body, 0).getOrThrow()
        assertEquals(3, r.pts.size); assertTrue(r.roads.isEmpty())
    }

    @Test fun motorGroupsBySegmentLinks() {
        val coords = (0..9).joinToString(",") { """{"lat":${30.25 - it * 0.001},"lon":${120.16 - it * 0.005}}""" }
        val body = """{"code":1,"data":{"paths":[{"distance":4000,"travel_time":700,"traffic_light_count":2,
          "coords":[$coords],
          "segments":[{"links":[{"begin_index":0,"end_index":2},{"begin_index":2,"end_index":4}]},{"links":[{"begin_index":4,"end_index":6}]},{"links":[{"begin_index":6,"end_index":9}]}],
          "group":[{"name":"一路","start_id":0,"count":2},{"name":"二路","start_id":2,"count":1}]}]}}"""
        val r = AmapWebRoute.parse(Mode.MOTO, body, 5).getOrThrow()   // 第几条越界退回第 0 条
        assertEquals(10, r.pts.size)
        assertEquals(listOf(OriginalRoute.Road("一路", 0, 6), OriginalRoute.Road("二路", 6, 9)), r.roads)
        assertEquals(700, r.timeS); assertEquals(2, r.lights)
    }

    @Test fun ridePolylineSteps() {
        val body = """{"code":1,"data":{"paths":[{"distance":3000,"duration":1200,"steps":[
          {"road":"龙井路","polyline":"120.16,30.25;120.15,30.25;bad;120.14,30.24"},{"road":"","polyline":"120.14,30.24;120.10,30.24"}]}]}}"""
        val r = AmapWebRoute.parse(Mode.BIKE, body, 0).getOrThrow()
        assertEquals(4, r.pts.size)
        assertEquals(2, r.roads.size)
        assertEquals(1200, r.timeS)
    }

    @Test fun verifyPageAndErrors() {
        val v = AmapWebRoute.parse(Mode.CAR, "<html><div id=\"punish-component\"></div><script src=\"AWSC/awsc.js\"></script></html>", 0)
        assertTrue(v.exceptionOrNull() is AmapWebRoute.NeedVerify)
        assertEquals(AmapWebRoute.VERIFY, v.exceptionOrNull()?.message)
        val html = AmapWebRoute.parse(Mode.CAR, "<html>维护中</html>", 0).exceptionOrNull()?.message!!
        assertTrue(html.contains("不是路线数据") && html.endsWith("已按起终点重新规划"))
        val code = AmapWebRoute.parse(Mode.CAR, """{"code":0,"message":"shareParam 过期"}""", 0).exceptionOrNull()?.message!!
        assertTrue(code.contains("code 0") && code.contains("过期"), code)
        assertTrue(AmapWebRoute.parse(Mode.CAR, """{"code":1,"path_list":[]}""", 0).isFailure)
        assertTrue(AmapWebRoute.parse(Mode.MOTO, """{"code":1,"data":{"paths":[{"coords":[{"lat":999,"lon":1}]}]}}""", 0).isFailure)
        assertTrue(AmapWebRoute.parse(Mode.CAR, """{"code":1,"path_list":[{"path":[{"segments":[{"coor":[[120,30]]}]}]}]}""", 0).isFailure)
        assertTrue(AmapWebRoute.parse(Mode.CAR, "{坏的", 0).isFailure)
    }

    @Test fun longRouteThinnedForGauge() {
        // 2 万点的原路线：解析照收，发仪表时 type 4 抽稀到 6000 以内
        val pts = (0 until 20_000).joinToString(",") { "[${120.0 + it * 0.0001},${30.25 + (if (it % 2 == 0) 0.0 else 0.0004)}]" }
        val r = AmapWebRoute.parse(Mode.CAR, """{"code":1,"path_list":[{"oneRoute":[$pts]}]}""", 0).getOrThrow()
        assertEquals(20_000, r.pts.size)
        val p = assertNotNull(MapPush.ghost(PosFrame(30.25, 120.0), r.pts.map { LatLon(it.lat, it.lon) }))
        val n = (p[10].toInt() and 0xFF) or ((p[11].toInt() and 0xFF) shl 8)
        assertTrue(n <= Bulk.GHOST_PTS, "$n")
        assertEquals(12 + 4 * (n - 1), p.size)
    }
}
