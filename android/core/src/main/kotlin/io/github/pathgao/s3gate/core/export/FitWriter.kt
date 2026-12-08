/*
 * 移植自 OpenRide firmware/core/fit.c（提交 2812376），Apache License 2.0。
 * 字段号来自公开的 FIT Profile，没有用 Garmin SDK 的代码。
 * 改动：Kotlin；整份记录一次写完（不需要回写文件头，也不要断电恢复）；去掉开发者字段（W'bal、目标功率等 B4 再加）；
 * record 加坡度（9）和左右平衡（30）；lap、session 加累计爬升和平均踏频；运动类型按模式（自行车 / 摩托）。
 */
package io.github.pathgao.s3gate.core.export

import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.record.EventRow
import io.github.pathgao.s3gate.core.record.TrackRow
import java.io.ByteArrayOutputStream
import kotlin.math.pow
import kotlin.math.roundToLong

/** FIT 文件的抬头信息 */
data class FitInfo(
    val mode: Mode,
    val startUtcMs: Long,
    /** 记录开始时的手机单调时钟（track.csv 的 t_ms 以它为零点换成 UTC） */
    val startT: Long,
    val tzOffsetS: Int,
    val serial: Long = 0,
    val product: Int = 1,
    /** App 版本 x100（0.3.0 → 30） */
    val swVersionX100: Int = 0,
    /** 0 = session 里不写 NP/IF/TSS */
    val ftpW: Int = 0,
)

/**
 * FIT activity 编码（设计文档 2.5 导出）：file_id、device_info、event（计时开始/暂停/继续/结束）、record（1 Hz）、lap、session、activity。
 * track.csv 只有记录中（没暂停）的行；暂停、继续、圈来自 events.csv（kind = pause / resume / lap）。
 */
object FitWriter {
    private const val FIT_EPOCH_S = 631065600L
    private const val PROFILE_VERSION = 2132

    private const val T_ENUM = 0x00; private const val T_U8 = 0x02; private const val T_S16 = 0x83; private const val T_U16 = 0x84
    private const val T_S32 = 0x85; private const val T_U32 = 0x86; private const val T_U32Z = 0x8C

    private const val M_FILE_ID = 0; private const val M_SESSION = 18; private const val M_LAP = 19; private const val M_RECORD = 20
    private const val M_EVENT = 21; private const val M_DEVICE_INFO = 23; private const val M_ACTIVITY = 34
    private const val L_RECORD = 0; private const val L_OTHER = 1

    private class F(val num: Int, val size: Int, val type: Int)

    private val REC = listOf(F(253, 4, T_U32), F(0, 4, T_S32), F(1, 4, T_S32), F(2, 2, T_U16), F(3, 1, T_U8), F(4, 1, T_U8),
        F(5, 4, T_U32), F(6, 2, T_U16), F(7, 2, T_U16), F(9, 2, T_S16), F(30, 1, T_U8))

    fun crc(start: Int, b: ByteArray, off: Int = 0, n: Int = b.size): Int {
        val t = intArrayOf(0x0000, 0xCC01, 0xD801, 0x1400, 0xF001, 0x3C00, 0x2800, 0xE401, 0xA001, 0x6C00, 0x7800, 0xB401, 0x5000, 0x9C01, 0x8801, 0x4400)
        var c = start
        for (i in off until off + n) {
            val x = b[i].toInt() and 0xFF
            var tmp = t[c and 0xF]; c = (c shr 4) and 0x0FFF; c = c xor tmp xor t[x and 0xF]
            tmp = t[c and 0xF]; c = (c shr 4) and 0x0FFF; c = c xor tmp xor t[(x shr 4) and 0xF]
        }
        return c
    }

    private class Buf { val o = ByteArrayOutputStream()
        fun u8(v: Long) { o.write((v and 0xFF).toInt()) }
        fun u16(v: Long) { u8(v); u8(v shr 8) }
        fun u32(v: Long) { u16(v); u16(v shr 16) }
        fun bytes() = o.toByteArray()
    }

    private class Stats(var startTs: Long, var startDist: Long) {
        var lastTs = startTs; var lastDist = startDist; var timerMs = 0L; var maxSpeed = 0L
        var hrSum = 0L; var hrN = 0; var maxHr = 0L; var pwSum = 0L; var pwN = 0; var maxPw = 0L
        var cadSum = 0L; var cadN = 0; var ascStart: Int? = null; var ascLast: Int? = null
        fun add(ts: Long, dist: Long, speed: Long, hr: Long, pw: Long, cad: Long, asc: Int?) {
            lastTs = ts; lastDist = dist
            if (speed != 0xFFFFL && speed > maxSpeed) maxSpeed = speed
            if (hr != 0xFFL) { hrSum += hr; hrN++; if (hr > maxHr) maxHr = hr }
            if (pw != 0xFFFFL) { pwSum += pw; pwN++; if (pw > maxPw) maxPw = pw }
            if (cad != 0xFFL && cad > 0) { cadSum += cad; cadN++ }
            if (asc != null) { if (ascStart == null) ascStart = asc; ascLast = asc }
        }
    }

    fun write(info: FitInfo, rows: List<TrackRow>, events: List<EventRow> = emptyList()): ByteArray {
        val data = Buf()
        fun ts(tMs: Long) = (info.startUtcMs + (tMs - info.startT)) / 1000 - FIT_EPOCH_S

        fun define(local: Int, global: Int, f: List<F>) {
            data.u8((0x40 or local).toLong()); data.u8(0); data.u8(0); data.u16(global.toLong()); data.u8(f.size.toLong())
            f.forEach { data.u8(it.num.toLong()); data.u8(it.size.toLong()); data.u8(it.type.toLong()) }
        }
        fun message(global: Int, f: List<F>, body: Buf.() -> Unit) {
            define(L_OTHER, global, f)
            data.u8(L_OTHER.toLong())
            val b = Buf().apply(body).bytes()
            require(b.size == f.sumOf { it.size }) { "消息 $global 长度不对" }
            data.o.write(b)
        }
        fun event(t: Long, type: Int) = message(M_EVENT, listOf(F(253, 4, T_U32), F(0, 1, T_ENUM), F(1, 1, T_ENUM))) { u32(t); u8(0); u8(type.toLong()) }

        val t0 = ts(info.startT)
        message(M_FILE_ID, listOf(F(0, 1, T_ENUM), F(1, 2, T_U16), F(2, 2, T_U16), F(3, 4, T_U32Z), F(4, 4, T_U32))) {
            u8(4); u16(255); u16(info.product.toLong()); u32(info.serial); u32(t0)
        }
        message(M_DEVICE_INFO, listOf(F(253, 4, T_U32), F(0, 1, T_U8), F(2, 2, T_U16), F(4, 2, T_U16), F(5, 2, T_U16))) {
            u32(t0); u8(0); u16(255); u16(info.product.toLong()); u16(info.swVersionX100.toLong())
        }
        event(t0, 0)  // timer start

        val ses = Stats(t0, 0); var lap = Stats(t0, 0); var laps = 0
        var running = true; var runningSince = t0; var lastTs = t0
        val np = NormPower()
        fun split(t: Long) { if (running) { val d = (t - runningSince) * 1000; ses.timerMs += d; lap.timerMs += d; runningSince = t } }

        fun summary(b: Buf, s: Stats) {
            val dist = s.lastDist - s.startDist
            val avg = if (s.timerMs > 0) dist * 10000 / s.timerMs else 0
            b.u32(s.startTs); b.u32((s.lastTs - s.startTs) * 1000); b.u32(s.timerMs); b.u32(dist)
            b.u16(minOf(avg, 0xFFFE)); b.u16(if (s.maxSpeed > 0) s.maxSpeed else 0xFFFF)
            b.u8(if (s.hrN > 0) s.hrSum / s.hrN else 0xFF); b.u8(if (s.hrN > 0) s.maxHr else 0xFF)
            b.u16(if (s.pwN > 0) s.pwSum / s.pwN else 0xFFFF); b.u16(if (s.pwN > 0) s.maxPw else 0xFFFF)
            b.u8(if (s.cadN > 0) s.cadSum / s.cadN else 0xFF)
            val a = s.ascLast?.let { l -> l - (s.ascStart ?: 0) }
            b.u16(a?.toLong()?.coerceIn(0, 0xFFFE) ?: 0xFFFF)
        }
        val sumF = listOf(F(2, 4, T_U32), F(7, 4, T_U32), F(8, 4, T_U32), F(9, 4, T_U32), F(13, 2, T_U16), F(14, 2, T_U16),
            F(15, 1, T_U8), F(16, 1, T_U8), F(19, 2, T_U16), F(20, 2, T_U16), F(17, 1, T_U8), F(21, 2, T_U16))
        val sesSumF = listOf(F(2, 4, T_U32), F(7, 4, T_U32), F(8, 4, T_U32), F(9, 4, T_U32), F(14, 2, T_U16), F(15, 2, T_U16),
            F(16, 1, T_U8), F(17, 1, T_U8), F(20, 2, T_U16), F(21, 2, T_U16), F(18, 1, T_U8), F(22, 2, T_U16))
        fun writeLap(trigger: Int) {
            split(lastTs)
            message(M_LAP, listOf(F(253, 4, T_U32), F(254, 2, T_U16), F(0, 1, T_ENUM), F(1, 1, T_ENUM), F(24, 1, T_ENUM)) + sumF) {
                u32(lastTs); u16(laps.toLong()); u8(9); u8(1); u8(trigger.toLong()); summary(this, lap)
            }
            laps++
            lap = Stats(lastTs, lap.lastDist).also { it.ascStart = lap.ascLast }
        }

        define(L_RECORD, M_RECORD, REC)
        val evs = events.filter { it.kind in setOf("pause", "resume", "lap") }.sortedBy { it.tMs }
        var ei = 0
        fun eventsUntil(tMs: Long) {
            while (ei < evs.size && evs[ei].tMs <= tMs) {
                val e = evs[ei++]
                val t = maxOf(ts(e.tMs), lastTs)
                when (e.kind) {
                    "pause" -> if (running) { split(t); running = false; event(t, 4); lastTs = t }
                    "resume" -> if (!running) { running = true; runningSince = t; event(t, 0); lastTs = t }
                    "lap" -> writeLap(0)
                }
            }
        }
        for (r in rows) {
            eventsUntil(r.tMs)
            val t = ts(r.tMs)
            if (t < lastTs) continue   // 时间倒退的行丢掉（FIT 要求单调）
            val fix = r.lat != null && r.lon != null
            val speed = r.speed?.let { (it / 3.6 * 1000).roundToLong().coerceIn(0, 0xFFFE) } ?: 0xFFFF
            val hr = r.hr?.toLong()?.coerceIn(0, 254) ?: 0xFF
            val cad = r.cad?.toLong()?.coerceIn(0, 254) ?: 0xFF
            val pw = r.pwr?.toLong()?.coerceIn(0, 0xFFFE) ?: 0xFFFF
            val dist = (r.distM * 100).roundToLong()
            data.u8(L_RECORD.toLong())
            data.u32(t)
            data.u32(if (fix) (r.lat!! * (2147483648.0 / 180.0)).toLong() else 0x7FFFFFFF)
            data.u32(if (fix) (r.lon!! * (2147483648.0 / 180.0)).toLong() else 0x7FFFFFFF)
            val alt = r.alt?.let { ((it + 500) * 5).roundToLong() }?.takeIf { it in 0..65534 } ?: 0xFFFF
            data.u16(alt)
            data.u8(hr); data.u8(cad); data.u32(dist); data.u16(speed); data.u16(pw)
            data.u16(r.grade?.let { (it * 100).roundToLong().coerceIn(-32767, 32767) } ?: 0x7FFF)
            // left_right_balance：低 7 位是百分比，最高位 1 = 这个百分比是右腿的。我们存的是左腿，写成右腿 = 100 − 左
            data.u8(r.bal?.let { (0x80 or (100 - it).coerceIn(0, 100)).toLong() } ?: 0xFF)
            ses.add(t, dist, speed, hr, pw, cad, r.ascM); lap.add(t, dist, speed, hr, pw, cad, r.ascM)
            if (pw != 0xFFFFL && running) np.add(pw.toInt())
            lastTs = t
        }
        eventsUntil(Long.MAX_VALUE)
        if (running) { split(lastTs); running = false; event(lastTs, 4) }
        if (laps == 0 || lap.lastTs > lap.startTs || lap.timerMs > 0) writeLap(7)

        val npW = np.get()
        val ftp = info.ftpW
        val sport = when (info.mode) { Mode.BIKE -> 2; Mode.MOTO -> 22; Mode.CAR -> 24 }
        message(M_SESSION, listOf(F(253, 4, T_U32), F(254, 2, T_U16), F(0, 1, T_ENUM), F(1, 1, T_ENUM), F(5, 1, T_ENUM), F(6, 1, T_ENUM),
            F(28, 1, T_ENUM)) + sesSumF + listOf(F(25, 2, T_U16), F(26, 2, T_U16), F(34, 2, T_U16), F(35, 2, T_U16), F(36, 2, T_U16), F(45, 2, T_U16))) {
            u32(lastTs); u16(0); u8(8); u8(1); u8(sport.toLong()); u8(0); u8(0)
            summary(this, ses)
            u16(0); u16(laps.toLong())
            u16(npW?.roundToLong() ?: 0xFFFF)
            u16(if (npW != null && ftp > 0) (tss(npW, ftp, np.n) * 10).roundToLong() else 0xFFFF)
            u16(if (npW != null && ftp > 0) (npW / ftp * 1000).roundToLong() else 0xFFFF)
            u16(if (ftp > 0) ftp.toLong() else 0xFFFF)
        }
        message(M_ACTIVITY, listOf(F(253, 4, T_U32), F(0, 4, T_U32), F(1, 2, T_U16), F(2, 1, T_ENUM), F(3, 1, T_ENUM), F(4, 1, T_ENUM), F(5, 4, T_U32))) {
            u32(lastTs); u32(ses.timerMs); u16(1); u8(0); u8(26); u8(1); u32(lastTs + info.tzOffsetS)
        }

        val body = data.bytes()
        val h = ByteArray(14)
        h[0] = 14; h[1] = 0x20; h[2] = (PROFILE_VERSION and 0xFF).toByte(); h[3] = (PROFILE_VERSION shr 8).toByte()
        for (i in 0 until 4) h[4 + i] = (body.size shr (8 * i)).toByte()
        ".FIT".toByteArray().copyInto(h, 8)
        val hc = crc(0, h, 0, 12); h[12] = hc.toByte(); h[13] = (hc shr 8).toByte()
        val c = crc(crc(0, h), body)
        return h + body + byteArrayOf(c.toByte(), (c shr 8).toByte())
    }

    private fun tss(np: Double, ftp: Int, seconds: Int) = seconds * np * (np / ftp) / (ftp * 3600.0) * 100.0

    /** 标准化功率：30 秒滑动平均的四次方均值再开四次方（ai-coach 2.x，和 OpenRide coach_np 同义）。不到 30 秒没有 */
    private class NormPower {
        private val win = ArrayDeque<Int>(); private var sum = 0L; private var acc = 0.0; private var k = 0; var n = 0
        fun add(w: Int) {
            n++; win.addLast(w); sum += w
            if (win.size > 30) sum -= win.removeFirst()
            if (win.size == 30) { acc += (sum / 30.0).pow(4); k++ }
        }
        fun get(): Double? = if (k == 0) null else (acc / k).pow(0.25)
    }

}
