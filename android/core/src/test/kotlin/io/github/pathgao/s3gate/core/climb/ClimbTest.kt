package io.github.pathgao.s3gate.core.climb

import kotlin.math.abs
import kotlin.random.Random
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

/**
 * 坡度管线用合成高程序列测（设计文档 B3 验收 1，阈值照 docs/free-climb.md 4.2、4.3）。
 * 18 km/h = 5 m/s，1 Hz 一个点。
 */
class ClimbTest {
    private val v = 18.0
    private fun hPa(altM: Double) = 1013.25 * Math.pow(1 - altM / 44330.0, 5.255)

    /** 跑 [s] 秒，h(d) 给高程，baro = 有气压计（噪声加在气压海拔上），否则噪声加在 GPS 海拔上 */
    private fun run(s: Int, baro: Boolean, noise: Double, seed: Int = 1, kmh: (Int) -> Double = { v }, h: (Double) -> Double):
        Triple<List<Double?>, Ascent, AltFusion> {
        val rnd = Random(seed)
        val fu = AltFusion(); val g = GradePipeline(); val a = Ascent()
        var d = 0.0
        val out = mutableListOf<Double?>()
        for (i in 0 until s) {
            val t = i * 1000L
            val k = kmh(i)
            d += k / 3.6
            val n = (rnd.nextDouble() * 2 - 1) * noise
            if (baro) { fu.onPressure(t, hPa(h(d) + n)); fu.onGps(t, h(d) + (rnd.nextDouble() * 2 - 1) * 8, 5.0) }
            else fu.onGps(t, h(d) + n, 5.0)
            val rel = fu.relAltM(t)!!
            out += g.update(d, rel, k, fu.hasBaro(t))
            a.update(rel, k, baro)
        }
        return Triple(out, a, fu)
    }

    @Test fun baroAltitudeFormula() {
        assertEquals(0.0, baroAltM(1013.25), 1e-6)
        assertEquals(1000.0, baroAltM(hPa(1000.0)), 0.01)
    }

    @Test fun flatBaroNoFakeGrade() {
        val (g, a) = run(600, baro = true, noise = 0.3) { 50.0 }
        val tail = g.drop(30).filterNotNull()
        assertTrue(tail.size > 500)
        assertTrue(tail.all { abs(it) < 1.0 }, "平路坡度最大 ${tail.maxOf { abs(it) }}")
        assertEquals(0.0, a.totalM)
    }

    @Test fun flatGpsNoFakeGrade() {
        val (g, a) = run(900, baro = false, noise = 2.0) { 50.0 }
        val tail = g.filterNotNull()
        assertTrue(tail.size > 700)
        assertTrue(tail.all { abs(it) < 1.0 }, "只有 GPS 平路坡度最大 ${tail.maxOf { abs(it) }}")
        assertEquals(0.0, a.totalM)
    }

    @Test fun noise2mNoAscentWithBaro() {
        val (_, a) = run(1200, baro = true, noise = 2.0, seed = 7) { 120.0 }
        assertEquals(0.0, a.totalM, "±2 m 噪声累计了爬升")
    }

    @Test fun rampSixPercentBaro() {
        // 前 500 m 平，之后 6 % 上坡
        val (g, a) = run(600, baro = true, noise = 0.3) { d -> if (d < 500) 100.0 else 100.0 + (d - 500) * 0.06 }
        val late = g.drop(200).filterNotNull()
        assertTrue(late.all { abs(it - 6.0) < 1.0 }, "6 % 坡读成 ${late.minOrNull()}..${late.maxOrNull()}")
        val climbed = (600 * 5.0 - 500) * 0.06
        assertTrue(abs(a.totalM - climbed) < 5, "爬升 ${a.totalM}，应约 $climbed")
    }

    @Test fun rampGpsOnlyIsCoarseButClose() {
        val (g, _) = run(900, baro = false, noise = 2.0) { d -> 100.0 + d * 0.05 }
        val late = g.drop(300).filterNotNull()
        assertTrue(late.isNotEmpty())
        assertTrue(late.all { abs(it - 5.0) < 1.0 }, "5 % 坡只有 GPS 读成 ${late.minOrNull()}..${late.maxOrNull()}")
    }

    @Test fun windowNeedsDistanceFirst() {
        val (g, _) = run(8, baro = true, noise = 0.0) { 0.0 }
        assertNull(g.last(), "走了 40 m 还不够 60 m 窗口的 80 %")
    }

    @Test fun freezesWhenStopped() {
        val (g, _) = run(200, baro = true, noise = 0.0, kmh = { i -> if (i < 120) v else 0.0 }) { d -> d * 0.08 }
        val moving = g[119]; val stopped = g.last()
        assertNotNull(moving)
        assertEquals(moving, stopped, "停车时冻结")
    }

    @Test fun clampsTo25() {
        val (g, _) = run(100, baro = true, noise = 0.0) { d -> d * 0.4 }
        assertEquals(25.0, g.last())
    }

    @Test fun ascentResets() {
        val a = Ascent()
        for (i in 0..200) a.update(i * 0.5, 15.0)
        assertTrue(a.totalM > 90)
        a.reset(); assertEquals(0.0, a.totalM)
    }
}
