package io.github.pathgao.s3gate.core.feed

import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.geo.Gcj02
import io.github.pathgao.s3gate.core.geo.PosFrame
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

class PhoneFeedTest {
    private fun fix(i: Int, kmh: Double = 18.0, alt: Double? = 50.0) =
        Fix(i * 1000L, 1_796_500_000_000L + i * 1000L, 30.0 + i * 0.000045, 120.0, alt, kmh, 0.0, 4.0, 12)

    @Test fun gcj02KnownPoint() {
        // 天安门：WGS-84 39.908720, 116.397500 → GCJ-02 约 39.910120, 116.403740（公开对照）
        val (la, lo) = Gcj02.fromWgs(39.90872, 116.3975)
        assertEquals(39.91012, la, 2e-4); assertEquals(116.40374, lo, 2e-4)
        assertEquals(48.0 to 2.0, Gcj02.fromWgs(48.0, 2.0), "国外不偏移")
    }

    @Test fun frameIdMatchesProtocol() {
        val f = PosFrame(30.04, 120.13)
        assertEquals(((300 * 7919 + 1201 * 104729) and 0x7FFF) or 1, f.id)
        val (x, y) = f.project(30.0 + 0.001, 120.1)
        assertEquals(0L, x); assertEquals(1106L, y)
    }

    /**
     * S2：`#p` 的平面坐标按 WGS-84 算，和底图、路线、全彩帧锚点（都是 WGS-84 投影）同一套。
     * 以前按 GCJ-02 算，杭州一带差约 500 m，仪表一直判「车开出全彩帧」
     */
    @Test fun positionIsWgs84() {
        val p = PhoneFeed()
        val f = Fix(0, 1_796_500_000_000L, 30.2465, 120.1555, 10.0, 30.0, 90.0, 4.0, 12)
        val msg = p.onFix(f, Mode.MOTO).first { it.startsWith("#p,") }.split(",")
        val fr = p.posFrame!!
        val (x, y) = fr.project(30.2465, 120.1555)
        assertEquals(fr.id.toString(), msg[1])
        assertEquals(x.toString(), msg[2]); assertEquals(y.toString(), msg[3])
        // 全彩帧锚点（FcFeeder）、底图、路线都按 WGS-84 投影；按 GCJ-02 投影会差出几百米
        val (gx, gy) = Gcj02.fromWgs(30.2465, 120.1555).let { fr.project(it.first, it.second) }
        assertTrue(Math.hypot((gx - x) / 10.0, (gy - y) / 10.0) > 300, "GCJ-02 在杭州偏几百米，这条测试才有意义")
    }

    @Test fun messagesPerMode() {
        val p = PhoneFeed()
        val first = p.onFix(fix(0), Mode.MOTO)
        assertTrue(first[0] == "#v,18", first.toString())
        assertTrue(first[1].startsWith("#p,"))
        assertTrue(first[2].startsWith("#SG,500,12,-1,4,0"), first.toString())
        // 车速不变不再发 #v；#SG 不变 3 秒内不发
        val second = p.onFix(fix(1), Mode.MOTO)
        assertEquals(1, second.size, second.toString())
        assertTrue(second[0].startsWith("#p,"))
        assertTrue(p.onFix(fix(3), Mode.MOTO).any { it.startsWith("#SG,") }, "3 秒保活")
        assertTrue((4..20).flatMap { p.onFix(fix(it), Mode.MOTO) }.none { it.startsWith("#CG") }, "摩托不发 #CG")
        // 自行车：走够 300 m（GPS 窗口）后有粗略坡度
        val bike = (21..120).flatMap { p.onFix(fix(it), Mode.BIKE) }.filter { it.startsWith("#CG") }
        assertTrue(bike.isNotEmpty() && bike.all { it.endsWith(",1") }, bike.takeLast(3).toString())
        // 停下：#p 朝向沿用，车速 0
        val stop = p.onFix(fix(121, kmh = 0.0).copy(bearing = 90.0), Mode.BIKE)
        assertTrue(stop.contains("#v,0"))
        assertTrue(stop.first { it.startsWith("#p,") }.endsWith(",0,0"))
    }

    @Test fun wheelDistancePreferred() {
        val p = PhoneFeed()
        p.onFix(fix(0), Mode.BIKE)
        p.onWheel(1000, 500); p.onWheel(1500, 520)
        p.onFix(fix(1), Mode.BIKE)
        assertEquals(20.0, p.snap.distM, 1e-9, "5 秒内有轮速就用轮速增量")
    }
}
