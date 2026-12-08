package io.github.pathgao.s3gate.phone

import android.Manifest
import android.annotation.SuppressLint
import android.content.Context
import android.content.pm.PackageManager
import android.media.AudioManager
import android.media.audiofx.Visualizer
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import io.github.pathgao.s3gate.core.gate.proto.Caps
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.phone.SpecAgc
import io.github.pathgao.s3gate.core.phone.SpecGate
import io.github.pathgao.s3gate.core.phone.Spectrum
import io.github.pathgao.s3gate.gate.DialCatalog
import io.github.pathgao.s3gate.gate.GateHub
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

/** 「让条条跟着音乐动」给界面看的 */
data class SpecUi(
    val enabled: Boolean = false,
    val permission: Boolean = false,
    /** false = 这台手机挂不上 Visualizer，或者放着音乐 10 秒一直读到全 0 */
    val capturable: Boolean = true,
    /** 正在读频谱、发给仪表 */
    val sending: Boolean = false,
)

/**
 * 音乐频谱（协议 2.18 `#SV`）：Visualizer 挂在系统输出（session 0）上取 FFT，压成 16 段发给仪表，
 * 让 car_waveclock、car_wave 的条条跟着跳。只读频段高度，不录音、不存、不发声音。
 *
 * 每 0.5 秒看一次 [SpecGate.shouldCapture]：开关、录音权限、仪表能力位 16、汽车模式、当前表盘、手机在放音乐，全满足才挂 Visualizer，
 * 任一条不满足马上释放。Visualizer 在主线程建和放；算频段、发消息在 GateHub.dispatcher 里。
 */
@SuppressLint("StaticFieldLeak")  // 只存 applicationContext
object MusicSpectrum {
    private const val TAG = "MusicSpectrum"
    private const val CHECK_MS = 500L
    /** 放着音乐连续这么多帧全 0（约 10 秒）就当这台手机采不到 */
    private const val ZERO_FRAMES = 200

    private lateinit var ctx: Context
    private val main = Handler(Looper.getMainLooper())
    private val scope by lazy { CoroutineScope(SupervisorJob() + GateHub.dispatcher) }
    private val _ui = MutableStateFlow(SpecUi())
    val ui: StateFlow<SpecUi> = _ui.asStateFlow()

    // 主线程
    private var vis: Visualizer? = null
    // GateHub.dispatcher
    private val agc = SpecAgc()
    private var lastAt = 0L
    private var zeros = 0

    fun init(c: Context) {
        if (::ctx.isInitialized) return
        ctx = c.applicationContext
        _ui.value = SpecUi(enabled = prefs().getBoolean(KEY_ON, false), permission = granted())
        scope.launch { while (isActive) { check(); delay(CHECK_MS) } }
    }

    /** 开关。打开时清掉「采不到」，再试一次 */
    fun setEnabled(on: Boolean) = scope.launch {
        prefs().edit().putBoolean(KEY_ON, on).apply()
        _ui.value = _ui.value.copy(enabled = on, permission = granted(), capturable = if (on) true else _ui.value.capturable)
        check()
    }

    /** 权限对话框回来：给了就打开 */
    fun permissionResult(ok: Boolean) { if (ok) setEnabled(true) else scope.launch { _ui.value = _ui.value.copy(permission = granted()) } }

    private fun granted() = ctx.checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED

    /** 在 dispatcher 里 */
    private fun check() {
        val g = GateHub.current
        val carIdx = g.dials?.getOrNull(Mode.CAR.ordinal)
        val am = ctx.getSystemService(AudioManager::class.java)
        val u = _ui.value.copy(permission = granted())
        val want = SpecGate.shouldCapture(SpecGate.In(
            enabled = u.enabled, permission = u.permission, capturable = u.capturable,
            gateHasCap = g.has(Caps.SPECTRUM), carMode = g.mode == Mode.CAR,
            dial = carIdx?.let { DialCatalog.find(Mode.CAR, it)?.name },
            musicActive = am?.isMusicActive == true,
        ))
        _ui.value = u.copy(sending = want)
        main.post { if (want) start() else stop() }
    }

    private val listener = object : Visualizer.OnDataCaptureListener {
        override fun onWaveFormDataCapture(v: Visualizer?, wave: ByteArray?, rate: Int) {}
        override fun onFftDataCapture(v: Visualizer?, fft: ByteArray?, rate: Int) {
            val f = fft?.copyOf() ?: return
            scope.launch { frame(f, rate) }
        }
    }

    /** 在 dispatcher 里：一帧 FFT → #SV。[rateMilliHz] 是采样率（毫赫） */
    private fun frame(fft: ByteArray, rateMilliHz: Int) {
        if (!_ui.value.sending || fft.size < 4) return
        val now = SystemClock.elapsedRealtime()
        if (now - lastAt < Spectrum.PERIOD_MS - 5) return   // 最多每秒 20 次
        val dt = if (lastAt == 0L) Spectrum.PERIOD_MS / 1000f else (now - lastAt) / 1000f
        lastAt = now
        zeros = if (fft.all { it.toInt() == 0 }) zeros + 1 else 0
        if (zeros >= ZERO_FRAMES) {
            Log.w(TAG, "放着音乐 10 秒一直读到 0，这台手机采不到系统声音")
            _ui.value = _ui.value.copy(capturable = false, sending = false)
            main.post { stop() }
            return
        }
        val binHz = rateMilliHz / 1000f / fft.size
        val bands = Spectrum.bands(Spectrum.visualizerMag(fft), binHz)
        GateHub.feed(listOf(Spectrum.encode(agc.step(bands, dt))))
    }

    /** 主线程 */
    private fun start() {
        if (vis != null) return
        try {
            val v = Visualizer(0)
            v.captureSize = minOf(Visualizer.getCaptureSizeRange()[1], 1024)
            v.setDataCaptureListener(listener, minOf(Visualizer.getMaxCaptureRate(), 20_000), false, true)
            v.enabled = true
            vis = v
            scope.launch { lastAt = 0; zeros = 0 }
            Log.i(TAG, "Visualizer 开：${v.captureSize} 点，${v.samplingRate / 1000} Hz")
        } catch (e: Throwable) {   // 有的手机不让挂全局输出（RuntimeException / UnsupportedOperationException）
            Log.w(TAG, "Visualizer 挂不上", e)
            scope.launch { _ui.value = _ui.value.copy(capturable = false, sending = false) }
        }
    }

    /** 主线程 */
    private fun stop() {
        val v = vis ?: return
        vis = null
        runCatching { v.enabled = false }
        v.release()
        Log.i(TAG, "Visualizer 关")
    }

    private fun prefs() = ctx.getSharedPreferences("spectrum", Context.MODE_PRIVATE)
    private const val KEY_ON = "on"
}
