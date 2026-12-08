package io.github.pathgao.s3gate.core.phone

import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.pow
import kotlin.math.sin
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

class SpectrumTest {
    private val rate = 44100f
    private val n = 1024

    /** 简单 DFT：汉宁窗正弦的幅度谱（和 Visualizer 一样 n/2+1 个点） */
    private fun sineMag(hz: Float, amp: Float = 1f): FloatArray {
        val x = FloatArray(n) { i -> (amp * sin(2 * PI * hz * i / rate) * (0.5 - 0.5 * cos(2 * PI * i / (n - 1)))).toFloat() }
        return FloatArray(n / 2 + 1) { k ->
            var re = 0.0; var im = 0.0
            for (i in 0 until n) { val a = 2 * PI * k * i / n; re += x[i] * cos(a); im -= x[i] * sin(a) }
            hypot(re, im).toFloat()
        }
    }

    private fun edge(j: Int, hi: Float) = Spectrum.F_LO * (hi / Spectrum.F_LO).pow(j.toFloat() / Spectrum.BANDS)

    @Test fun sineLandsInItsBand() {
        val bin = rate / n
        for (hz in listOf(90f, 250f, 1000f, 3000f, 7000f)) {
            val b = Spectrum.bands(sineMag(hz), bin)
            val j = b.indices.maxBy { b[it] }
            assertTrue(hz >= edge(j, Spectrum.F_HI) - 2 * bin && hz <= edge(j + 1, Spectrum.F_HI) + 2 * bin, "$hz Hz 落在第 $j 段")
        }
    }

    @Test fun bandsAreLogSpaced() {
        val r0 = edge(1, Spectrum.F_HI) / edge(0, Spectrum.F_HI)
        val r15 = edge(16, Spectrum.F_HI) / edge(15, Spectrum.F_HI)
        assertEquals(r0, r15, 1e-3f)
        assertEquals(Spectrum.F_HI, edge(16, Spectrum.F_HI), 0.5f)
        // 平的谱：每段都是 1
        val flat = Spectrum.bands(FloatArray(513) { 1f }, rate / n)
        flat.forEach { assertEquals(1f, it, 1e-5f) }
    }

    /** 和固件 ms_bands / ms_agc_step 同一组输入的结果（main/music_spec.c 算的，见 test/test_music_spec.c 同源算法） */
    @Test fun sameAsFirmware() {
        val mag = FloatArray(257) { k -> 50f / (1 + k * 0.1f) + (k % 7) }
        val b = Spectrum.bands(mag, 31.25f)
        val want = floatArrayOf(43.6667f, 41.4615f, 39.7143f, 37.7955f, 29.0965f, 27.9641f, 22.8869f, 20.3543f, 16.7854f, 14.4661f,
            12.0390f, 9.6940f, 8.2633f, 7.2021f, 6.2947f, 5.4576f)
        for (j in 0 until 16) assertEquals(want[j], b[j], 2e-3f)
        val agc = SpecAgc(6f)
        val frames = listOf(
            intArrayOf(156, 161, 166, 171, 166, 172, 169, 171, 169, 169, 167, 164, 164, 165, 166, 166),
            intArrayOf(187, 193, 199, 205, 199, 206, 203, 205, 202, 203, 201, 197, 197, 197, 199, 199),
            intArrayOf(165, 171, 178, 184, 177, 184, 181, 183, 181, 181, 179, 175, 175, 176, 177, 177),
        )
        for (f in 0 until 3) {
            val got = agc.step(FloatArray(16) { b[it] * if (f == 2) 0.2f else 1f }, 0.05f)
            for (j in 0 until 16) assertTrue(abs(got[j] - frames[f][j]) <= 1, "帧 $f 段 $j：${got[j]} vs ${frames[f][j]}")
        }
    }

    @Test fun agcRisesFastFallsSlow() {
        val bin = rate / n
        val loud = Spectrum.bands(sineMag(1000f, 0.5f), bin)
        val j = loud.indices.maxBy { loud[it] }
        val agc = SpecAgc(-40f)
        val first = agc.step(loud, 0.05f)[j]
        assertTrue(first > 200, "一帧就上去：$first")
        repeat(10) { agc.step(loud, 0.05f) }
        val silent = FloatArray(16)
        val after1 = agc.step(silent, 0.05f)[j]
        assertTrue(after1 in 121..249, "一帧落不完：$after1")
        var v = after1
        repeat(20) { v = agc.step(silent, 0.05f)[j] }
        assertEquals(0, v)
    }

    @Test fun agcQuietIsZero() {
        val agc = SpecAgc()
        val out = agc.step(FloatArray(16) { 0.5f }, 0.05f)   // 量化噪声级别
        assertTrue(out.all { it == 0 })
    }

    @Test fun agcAdaptsToSofterMusic() {
        val agc = SpecAgc(-40f)
        val loud = FloatArray(16) { 100f / (it + 1) }
        repeat(20) { agc.step(loud, 0.05f) }
        val soft = FloatArray(16) { loud[it] * 0.1f }
        var early = 0
        repeat(4) { early = agc.step(soft, 0.05f)[0] }
        var late = 0
        repeat(80) { late = agc.step(soft, 0.05f)[0] }
        assertTrue(early < 200 && late > early + 40, "early $early late $late")
    }

    @Test fun visualizerFormat() {
        // [0] 直流、[1] 奈奎斯特、之后 (re, im)
        val fft = byteArrayOf(10, -4, 3, 4, -6, 8, 0, 0)
        val m = Spectrum.visualizerMag(fft)
        assertEquals(5, m.size)
        assertEquals(10f, m[0]); assertEquals(5f, m[1]); assertEquals(10f, m[2]); assertEquals(0f, m[3]); assertEquals(4f, m[4])
    }

    @Test fun encodeDecodeRoundTrip() {
        for (n in 1..32) {
            val v = IntArray(n) { (it * 37 + n * 11) and 255 }
            val s = Spectrum.encode(v)
            assertTrue(s.startsWith("#SV,$n,"))
            assertContentEquals(v, Spectrum.decode(s))
        }
        assertEquals("#SV,16,00FF100F0102030405060708090AAA55",
            Spectrum.encode(intArrayOf(0, 255, 16, 15, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 170, 85)))
        assertEquals(39, Spectrum.encode(IntArray(16)).length)   // 一条 39 字节，20 Hz 780 B/s
        assertEquals("#SV,2,00FF", Spectrum.encode(intArrayOf(-5, 300)))   // 夹到 0..255
        assertFailsWith<IllegalArgumentException> { Spectrum.encode(IntArray(0)) }
        assertFailsWith<IllegalArgumentException> { Spectrum.encode(IntArray(33)) }
        for (bad in listOf("#SV,0,", "#SV,33,00", "#SV,2,ABC", "#SV,2,ABXY", "#SV,,AB", "#SP,1,AB", "#SV,1,-1")) assertNull(Spectrum.decode(bad), bad)
        // 发送队列里同类只留最新一条
        assertEquals("#SV", io.github.pathgao.s3gate.core.gate.link.GateTxQueue.classOf(Spectrum.encode(IntArray(16))))
    }

    private fun gate(caps: Int, dial: String? = "waveclock", music: Boolean = true, car: Boolean = true, enabled: Boolean = true,
                     permission: Boolean = true, capturable: Boolean = true) =
        SpecGate.shouldCapture(SpecGate.In(enabled, permission, capturable, SpecGate.capOk(caps), car, dial, music))

    /** 能力位四种组合：只有新 App 对新固件才发。老 App 没有这段代码，永远不发 */
    @Test fun capsFourCombos() {
        val oldFw = 0xc0ef
        val newFw = 0x1c0ef
        val newApp = { caps: Int -> gate(caps) }
        val oldApp = { _: Int -> false }
        assertTrue(newApp(newFw))
        assertFalse(newApp(oldFw))
        assertFalse(oldApp(newFw))
        assertFalse(oldApp(oldFw))
        assertTrue(SpecGate.capOk(newFw)); assertFalse(SpecGate.capOk(oldFw))
    }

    @Test fun onlyWhenEveryConditionHolds() {
        val caps = 0x1c0ef
        assertTrue(gate(caps, dial = "wave"))
        assertFalse(gate(caps, dial = "digiclock"))
        assertFalse(gate(caps, dial = null))
        assertFalse(gate(caps, music = false))
        assertFalse(gate(caps, car = false))
        assertFalse(gate(caps, enabled = false))
        assertFalse(gate(caps, permission = false))
        assertFalse(gate(caps, capturable = false))
    }

    @Test fun smoothIsFrameRateIndependent() {
        // 同样 0.2 秒：4 帧 × 50 ms 和 2 帧 × 100 ms 落到差不多的高度
        fun fall(frames: Int, dt: Float): Int {
            val a = SpecAgc(-40f)
            val loud = FloatArray(16) { 50f }
            repeat(20) { a.step(loud, 0.05f) }
            val quietish = FloatArray(16) { 50f * 0.03f }   // 低 30 dB，不算安静
            var v = 0
            repeat(frames) { v = a.step(quietish, dt)[0] }
            return v
        }
        assertTrue(abs(fall(4, 0.05f) - fall(2, 0.1f)) <= 3)
    }
}
