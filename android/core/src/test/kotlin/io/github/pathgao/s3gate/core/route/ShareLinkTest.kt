package io.github.pathgao.s3gate.core.route

import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.geo.Gcj
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** G16 分享解析。样例是按高德分享里出现的格式手写的，坐标、名字、shareParam 都是编的 */
class ShareLinkTest {
    private val share = "ABCDEFGHIJKLMNOP1234"

    @Test fun findsLinkInChineseText() {
        val t = "我在高德地图上规划了一条从西湖到灵隐寺的摩托车路线，快来看看吧 https://surl.amap.com/Ab12Cd3 （来自高德地图）"
        assertEquals("https://surl.amap.com/Ab12Cd3", ShareLink.findLink(t))
        assertEquals("西湖" to "灵隐寺", ShareLink.namesFromText(t))
        assertNull(ShareLink.findLink("没有链接的文字"))
    }

    @Test fun myLocationIsNotAName() {
        assertEquals(null to "灵隐寺", ShareLink.namesFromText("从我的位置到灵隐寺的路线 https://surl.amap.com/x"))
    }

    @Test fun routePageR() {
        val url = "https://m.amap.com/navigation/motormap/saddr=&daddr=&__r=30.25,120.16,%E8%A5%BF%E6%B9%96,30.24,120.10,%E7%81%B5%E9%9A%90%E5%AF%BA,,11,2,,,,$share,0"
        val t = assertNotNull(ShareLink.parse(url))
        assertEquals(Mode.MOTO, t.mode)
        assertEquals(2, t.pathIdx)
        assertEquals("西湖", t.from?.name)
        assertEquals("灵隐寺", t.to.name)
        assertEquals(30.24, t.to.lat); assertEquals(120.10, t.to.lon)
        assertEquals(share, t.shareParam)
    }

    @Test fun callAppPageEncodedTwice() {
        // 跳转页把给安卓高德的参数整个编码了两层，类型只在字段 8 里
        val inner = "androidamap://shorturl?r=30.25,120.16,A,30.24,120.10,B,,3,0,,,,$share,0"
        val once = java.net.URLEncoder.encode(inner, "UTF-8")
        val twice = java.net.URLEncoder.encode("https://x.amap.com/callAPP?android=$once", "UTF-8")
        val t = assertNotNull(ShareLink.parse("https://wb.amap.com/?p=$twice"))
        assertEquals(Mode.BIKE, t.mode)
        assertEquals("B", t.to.name)
    }

    @Test fun saddrDaddr() {
        val t = assertNotNull(ShareLink.parse("https://m.amap.com/navigation/carmap/?shareParam=$share&saddr=120.16,30.25,%E8%B5%B7&daddr=120.10,30.24,%E7%BB%88"))
        assertEquals(Mode.CAR, t.mode)
        assertEquals(30.25, t.from?.lat); assertEquals(120.16, t.from?.lon)
        assertEquals("终", t.to.name)
    }

    @Test fun amapUriWithViasAndGps() {
        val u = "amapuri://route/plan?sourceApplication=x&slat=30.25&slon=120.16&sname=A&dlat=30.24&dlon=120.10&dname=B&dev=1&t=0" +
            "&vian=2&vialats=30.245|30.243&vialons=120.15|120.12&vianames=V1|V2"
        val t = assertNotNull(ShareLink.parse(u))
        assertEquals(Mode.CAR, t.mode)
        assertEquals(2, t.vias.size)
        assertEquals("V2", t.vias[1].name)
        // dev=1：WGS-84 换成 GCJ-02
        val (gl, go) = Gcj.fromWgs(30.24, 120.10)
        assertEquals(gl, t.to.lat, 1e-9); assertEquals(go, t.to.lon, 1e-9)
        assertNull(t.shareParam)
    }

    @Test fun nestedSchemaAndElebike() {
        val inner = "amapuri://route/plan?dlat=30.24&dlon=120.10&dname=B&dev=0&t=3&rideType=elebike"
        val t = assertNotNull(ShareLink.parse("https://wb.amap.com/?schema=" + java.net.URLEncoder.encode(inner, "UTF-8")))
        assertNull(t.from)
        assertTrue(t.elebike)
        assertEquals(Mode.BIKE, t.mode)
    }

    @Test fun rejectsGarbage() {
        assertNull(ShareLink.parse("https://surl.amap.com/abc"))
        assertNull(ShareLink.parse("__r=1,2,3"))
        assertNull(ShareLink.parse("amapuri://route/plan?dlat=999&dlon=1"))
    }

    @Test fun decodeKeepsPlusAndBadPercent() {
        assertEquals("a+b 100%", ShareLink.decode("a+b%20100%"))
        assertEquals("路😀", ShareLink.decode("%E8%B7%AF😀"))
    }

    @Test fun resolverFollowsRedirectsAndScript() {
        val pages = mapOf(
            "https://surl.amap.com/Ab12" to ShareResolver.Page("https://wb.amap.com/s?id=1", ""),
            "https://wb.amap.com/s?id=1" to ShareResolver.Page(null, "<script>location.href='/navigation/carmap/go'</script>"),
            "https://wb.amap.com/navigation/carmap/go" to ShareResolver.Page(null,
                "<a href=\"https://m.amap.com/navigation/carmap/__r=30.25,120.16,A,30.24,120.10,B,,0,1,,,,$share,0\">"),
        )
        val seen = mutableListOf<String>()
        val r = ShareResolver({ seen += it; pages[it] ?: error("没有 $it") }).resolve("看看 https://surl.amap.com/Ab12")
        val t = assertNotNull(r.trip, r.why)
        assertEquals(1, t.pathIdx)
        assertEquals(Mode.CAR, t.mode)
        assertEquals(3, seen.size)
    }

    @Test fun resolverDegradesGracefully() {
        val r = ShareResolver({ throw java.io.IOException("断网") }).resolve("从A到B的路线 https://surl.amap.com/x")
        assertNull(r.trip)
        assertTrue(r.why!!.contains("断网"))
        assertEquals("A" to "B", r.names)
        val loop = ShareResolver({ ShareResolver.Page(it, "") }).resolve("https://surl.amap.com/y")
        assertNull(loop.trip)
        assertEquals("分享内容里没有地图链接", ShareResolver({ error("x") }).resolve("hello").why)
    }

    @Test fun noOriginalRouteFailsWithReason() {
        val t = SharedTrip(null, NamedPt("B", 30.0, 120.0))
        val r = NoOriginalRoute.load(t)
        assertTrue(r.isFailure)
        assertEquals(NoOriginalRoute.WHY, r.exceptionOrNull()?.message)
    }
}
