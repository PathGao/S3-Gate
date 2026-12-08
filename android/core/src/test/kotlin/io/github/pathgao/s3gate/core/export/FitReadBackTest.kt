package io.github.pathgao.s3gate.core.export

import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.record.EventRow
import io.github.pathgao.s3gate.core.record.TrackRow
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

/**
 * FIT 导出用独立解析器读回（设计文档 B3 验收 1）。[FitDecoder] 只按 FIT 文件格式（文件头、定义消息、数据消息、CRC）
 * 通用地解，不用 [FitWriter] 的任何常量或字段表；字段号和比例按公开 FIT Profile 写在测试里。
 */
class FitReadBackTest {
    /** 通用 FIT 解码：返回 (全局消息号, 字段号 → 原始无符号/有符号值) 的列表；校验头 CRC 和文件 CRC */
    object FitDecoder {
        data class Msg(val global: Int, val f: Map<Int, Long>)

        private fun crc16(b: ByteArray, from: Int, to: Int): Int {
            var crc = 0
            for (i in from until to) {
                crc = crc xor (b[i].toInt() and 0xFF)
                repeat(8) { crc = if (crc and 1 != 0) (crc ushr 1) xor 0xA001 else crc ushr 1 }
            }
            return crc
        }

        fun decode(b: ByteArray): List<Msg> {
            fun u(i: Int, n: Int): Long { var v = 0L; for (k in 0 until n) v = v or ((b[i + k].toLong() and 0xFF) shl (8 * k)); return v }
            val hs = b[0].toInt()
            require(hs == 12 || hs == 14)
            require(String(b, 8, 4) == ".FIT") { "没有 .FIT 标记" }
            val size = u(4, 4).toInt()
            require(hs + size + 2 == b.size) { "长度 ${b.size} ≠ 头 $hs + 数据 $size + 2" }
            if (hs == 14 && u(12, 2) != 0L) require(u(12, 2).toInt() == crc16(b, 0, 12)) { "头 CRC 不对" }
            require(u(hs + size, 2).toInt() == crc16(b, 0, hs + size)) { "文件 CRC 不对" }
            class Def(val global: Int, val fields: List<Triple<Int, Int, Int>>, val dev: Int)
            val defs = HashMap<Int, Def>()
            val out = mutableListOf<Msg>()
            var i = hs
            while (i < hs + size) {
                val h = b[i].toInt() and 0xFF; i++
                require(h and 0x80 == 0) { "不支持压缩时间头" }
                val local = h and 0x0F
                if (h and 0x40 != 0) {
                    require(b[i + 1].toInt() == 0) { "只解小端" }
                    val g = u(i + 2, 2).toInt(); val n = b[i + 4].toInt() and 0xFF; i += 5
                    val fs = (0 until n).map { Triple(b[i + it * 3].toInt() and 0xFF, b[i + it * 3 + 1].toInt() and 0xFF, b[i + it * 3 + 2].toInt() and 0xFF) }
                    i += n * 3
                    var dev = 0
                    if (h and 0x20 != 0) { val nd = b[i].toInt() and 0xFF; i++; for (k in 0 until nd) dev += b[i + k * 3 + 1].toInt() and 0xFF; i += nd * 3 }
                    defs[local] = Def(g, fs, dev)
                } else {
                    val d = defs[local] ?: error("本地类型 $local 没定义")
                    val m = HashMap<Int, Long>()
                    d.fields.forEach { (num, sz, type) ->
                        if (sz <= 4) {
                            var v = u(i, sz)
                            val signed = (type and 0x1F) in setOf(1, 3, 5)   // sint8/16/32
                            if (signed && v and (1L shl (sz * 8 - 1)) != 0L) v -= 1L shl (sz * 8)
                            m[num] = v
                        }
                        i += sz
                    }
                    i += d.dev
                    out += Msg(d.global, m)
                }
            }
            return out
        }
    }

    private val start = 1_796_500_000_000L   // 2026-12-07 左右
    private fun rows() = (0 until 600).map { i ->
        TrackRow(5_000 + i * 1000L, 30.0 + i * 4.5e-5, 120.0 + i * 1e-5, 100.0 + i * 0.1, 18.0, 0, 4.0, 18.0 + (i % 3), 2, i * 5.0,
            90, 130 + i % 20, 200 + i % 50, 48, 2.5, i / 10, null)
    }

    @Test fun readsBackFieldsDurationDistance() {
        val events = listOf(EventRow(5_000 + 200_000, "pause"), EventRow(5_000 + 260_000, "resume"), EventRow(5_000 + 400_000, "lap"))
        // 暂停期间 track.csv 没有行：去掉 200..259 秒
        val rs = rows().filter { it.tMs < 205_000 || it.tMs >= 265_000 }
        val fit = FitWriter.write(FitInfo(Mode.BIKE, start, 5_000, 28_800, ftpW = 250), rs, events)
        val msgs = FitDecoder.decode(fit)
        val fitEpoch = 631_065_600L
        val t0 = start / 1000 - fitEpoch

        val fileId = msgs.first { it.global == 0 }
        assertEquals(4L, fileId.f[0]); assertEquals(t0, fileId.f[4])

        val rec = msgs.filter { it.global == 20 }
        assertEquals(rs.size, rec.size)
        val r0 = rec.first(); val rN = rec.last()
        assertEquals(t0, r0.f[253]); assertEquals(t0 + 599, rN.f[253])
        assertEquals(30.0, r0.f[0]!! * 180.0 / 2147483648.0, 1e-6)
        assertEquals(120.0 + 599e-5, rN.f[1]!! * 180.0 / 2147483648.0, 1e-6)
        assertEquals(100.0, r0.f[2]!! / 5.0 - 500, 0.2)              // altitude scale 5 offset 500
        assertEquals(599 * 5.0, rN.f[5]!! / 100.0, 0.01)              // distance cm
        assertEquals(18.0, r0.f[6]!! / 1000.0 * 3.6, 0.01)            // speed mm/s
        assertEquals(130L, r0.f[3]); assertEquals(90L, r0.f[4]); assertEquals(200L, r0.f[7])
        assertEquals(250L, r0.f[9])                                   // grade 0.01 %
        assertEquals(0x80L or 52L, r0.f[30])                          // 右腿 52 % = 左腿 48 %

        val ev = msgs.filter { it.global == 21 }.map { it.f[1] }
        assertEquals(listOf(0L, 4L, 0L, 4L), ev, "开始、暂停、继续、结束")

        val laps = msgs.filter { it.global == 19 }
        assertEquals(2, laps.size)
        val ses = msgs.single { it.global == 18 }
        assertEquals(2L, ses.f[5])                                    // cycling
        assertEquals(599_000L, ses.f[7])                              // total_elapsed_time ms
        assertEquals((599 - 60) * 1000L, ses.f[8])                    // total_timer_time：去掉 60 秒暂停
        assertEquals(599 * 500L, ses.f[9])                            // total_distance cm
        assertEquals(2L, ses.f[26])                                   // num_laps
        assertEquals(59L, ses.f[22])                                  // total_ascent m（0..59）
        assertEquals(250L, ses.f[45])
        assertTrue(ses.f[34]!! in 200..250, "NP ${ses.f[34]}")
        assertEquals(laps.sumOf { it.f[9]!! }, ses.f[9], "各圈距离加起来等于全程")
        val act = msgs.single { it.global == 34 }
        assertEquals(1L, act.f[1]); assertEquals(rN.f[253]!! + 28_800, act.f[5])
    }

    @Test fun motoWithoutSensors() {
        val rs = rows().take(10).map { it.copy(hr = null, cad = null, pwr = null, bal = null, grade = null, lat = null, lon = null) }
        val msgs = FitDecoder.decode(FitWriter.write(FitInfo(Mode.MOTO, start, 5_000, 0), rs))
        val r = msgs.first { it.global == 20 }
        assertEquals(0x7FFFFFFFL, r.f[0]); assertEquals(0xFFL, r.f[3]); assertEquals(0xFFFFL, r.f[7]); assertEquals(0x7FFFL, r.f[9])
        assertEquals(22L, msgs.single { it.global == 18 }.f[5])
        assertEquals(0xFFFFL, msgs.single { it.global == 18 }.f[34], "没有功率就没有 NP")
    }

    @Test fun gpxHasTrackAndExtensions() {
        val g = GpxWriter.write("测试 <1>", start, 5_000, rows().take(3))
        assertTrue(g.contains("""<trkpt lat="30.0000000" lon="120.0000000"><ele>100.0</ele><time>"""))
        assertTrue(g.contains("<gpxtpx:hr>130</gpxtpx:hr><gpxtpx:cad>90</gpxtpx:cad>"))
        assertTrue(g.contains("<power>200</power>"))
        assertTrue(g.contains("测试 &lt;1&gt;"))
        assertEquals(3, Regex("<trkpt ").findAll(g).count())
    }
}
