package io.github.pathgao.s3gate.core.phone

import kotlin.math.ceil
import kotlin.math.exp
import kotlin.math.hypot
import kotlin.math.log10
import kotlin.math.ln
import kotlin.math.pow
import kotlin.math.roundToInt
import kotlin.math.sqrt

/**
 * 音乐频谱（协议 2.18 `#SV`）：把系统输出的 FFT 压成 16 段，做自动增益和平滑，发给仪表让 car_waveclock、car_wave 的条条跳。
 * 算法和固件 main/music_spec.c 的 ms_bands / ms_agc_step 一样（仪表麦克风那一路用那份），常数改了两边一起改。
 * 只有频段高度，没有声音。
 */
object Spectrum {
    const val BANDS = 16
    const val MAX = 32
    const val F_LO = 60f
    const val F_HI = 8000f
    const val RANGE_DB = 36f
    const val FALL_DB = 6f
    const val TILT_DB = 3f
    const val UP_S = 0.03f
    const val DOWN_S = 0.18f
    /** Visualizer 的 FFT 是 8 位整数，幅度 1 左右就是量化噪声 */
    const val PHONE_FLOOR_DB = 6f
    /** 发送间隔：每秒 20 次 */
    const val PERIOD_MS = 50L
    /** 用这两个表盘时才发（固件表盘名，dials.json 的 name） */
    val DIALS = setOf("waveclock", "wave")

    /** 第 j 段的下沿 */
    private fun edge(j: Int, nb: Int, hi: Float) = F_LO * (hi / F_LO).pow(j.toFloat() / nb)

    /**
     * FFT 幅度 → [nb] 段：60 Hz 到 min(8 kHz, 最高频率) 按对数等分，段内取均方根，段内一个点都没有时取离段中心最近的点。
     * [mag] 下标 k 的频率是 k × [binHz]
     */
    fun bands(mag: FloatArray, binHz: Float, nb: Int = BANDS): FloatArray {
        val n = mag.size
        val hi = minOf((n - 1) * binHz, F_HI)
        return FloatArray(nb) { j ->
            val lo = edge(j, nb, hi); val up = edge(j + 1, nb, hi)
            val k0 = ceil(lo / binHz).toInt(); val k1 = minOf(ceil(up / binHz).toInt(), n)
            if (k1 <= k0) mag[minOf((sqrt(lo * up) / binHz).roundToInt(), n - 1)]
            else { var s = 0f; for (k in k0 until k1) s += mag[k] * mag[k]; sqrt(s / (k1 - k0)) }
        }
    }

    /**
     * Visualizer.getFft / onFftDataCapture 的格式：[0] 直流实部、[1] 奈奎斯特实部、之后每点一对（实部、虚部），都是有符号字节。
     * 返回 n/2+1 个幅度，第 k 个的频率 k × 采样率 / n
     */
    fun visualizerMag(fft: ByteArray): FloatArray {
        val n = fft.size
        val out = FloatArray(n / 2 + 1)
        out[0] = kotlin.math.abs(fft[0].toFloat())
        out[n / 2] = kotlin.math.abs(fft[1].toFloat())
        for (k in 1 until n / 2) out[k] = hypot(fft[2 * k].toFloat(), fft[2 * k + 1].toFloat())
        return out
    }

    /** `#SV,<段数>,<每段两位十六进制>`。段数 1..32，值夹到 0..255 */
    fun encode(v: IntArray): String {
        require(v.size in 1..MAX) { "段数 ${v.size} 不在 1..$MAX" }
        val sb = StringBuilder("#SV,").append(v.size).append(',')
        for (x in v) { val b = x.coerceIn(0, 255); sb.append(HEX[b shr 4]).append(HEX[b and 15]) }
        return sb.toString()
    }

    /** [encode] 的反过来（测试、协议日志用）。格式不对返回 null */
    fun decode(s: String): IntArray? {
        val t = s.trim()
        if (!t.startsWith("#SV,")) return null
        val parts = t.substring(4).split(',')
        if (parts.size != 2) return null
        val n = parts[0].toIntOrNull()?.takeIf { it in 1..MAX && parts[0].length <= 3 } ?: return null
        val h = parts[1]
        if (h.length != n * 2) return null
        val out = IntArray(n)
        for (i in 0 until n) out[i] = h.substring(2 * i, 2 * i + 2).toIntOrNull(16)?.takeIf { h[2 * i] != '-' } ?: return null
        return out
    }

    private const val HEX = "0123456789ABCDEF"
}

/** 自动增益和平滑（同固件 ms_agc_t）：上升快、下降慢；跟踪最响一段，往下 36 dB 算 0；安静全 0 */
class SpecAgc(private val floorDb: Float = Spectrum.PHONE_FLOOR_DB) {
    var peakDb = floorDb + Spectrum.RANGE_DB; private set
    private val lvl = FloatArray(Spectrum.MAX)

    /** 一帧：[band] 是 [Spectrum.bands] 的输出，[dtS] 离上一帧的秒数。返回各段 0..255 */
    fun step(band: FloatArray, dtS: Float): IntArray {
        val nb = minOf(band.size, Spectrum.MAX)
        val dt = dtS.coerceIn(0f, 1f)
        val octs = ln(Spectrum.F_HI / Spectrum.F_LO) / ln(2f)
        val raw = FloatArray(nb) { j -> 20 * log10(band[j] + 1e-9f) }
        val db = FloatArray(nb) { j -> raw[j] + Spectrum.TILT_DB * (j.toFloat() / nb * octs) }
        val mx = db.maxOrNull() ?: -1000f
        if (mx > peakDb) peakDb = mx else peakDb -= Spectrum.FALL_DB * dt
        peakDb = maxOf(peakDb, floorDb + Spectrum.RANGE_DB / 3)
        val quiet = (raw.maxOrNull() ?: -1000f) < floorDb   // 安静按没补倾斜的看
        val up = 1 - exp(-dt / Spectrum.UP_S); val down = 1 - exp(-dt / Spectrum.DOWN_S)
        return IntArray(nb) { j ->
            val t = if (quiet) 0f else ((db[j] - (peakDb - Spectrum.RANGE_DB)) / Spectrum.RANGE_DB).coerceIn(0f, 1f)
            lvl[j] += (t - lvl[j]) * (if (t > lvl[j]) up else down)
            if (t == 0f && lvl[j] < 0.004f) lvl[j] = 0f
            (lvl[j] * 255).roundToInt().coerceIn(0, 255)
        }
    }
}

/** 什么时候发 `#SV`（协议 2.18「何时发」）。每一条都要满足 */
object SpecGate {
    /** 仪表 G,H 能力位 16 */
    const val CAP = io.github.pathgao.s3gate.core.gate.proto.Caps.SPECTRUM

    data class In(
        /** 用户打开了「让条条跟着音乐动」 */
        val enabled: Boolean,
        /** 有录音权限 */
        val permission: Boolean,
        /** 这台手机挂不上 Visualizer 时为 false */
        val capturable: Boolean,
        /** 会话 READY 且 G,H 带能力位 16 */
        val gateHasCap: Boolean,
        /** 仪表当前模式是汽车 */
        val carMode: Boolean,
        /** 仪表当前表盘名（固件名），不知道是 null */
        val dial: String?,
        /** 手机在放音乐 */
        val musicActive: Boolean,
    )

    fun shouldCapture(i: In) = i.enabled && i.permission && i.capturable && i.gateHasCap && i.carMode && i.dial in Spectrum.DIALS && i.musicActive

    /** App 这边的能力判断：老固件 caps 没有位 16 */
    fun capOk(caps: Int) = caps and (1 shl CAP) != 0
}
