package io.github.pathgao.s3gate.nav

import android.annotation.SuppressLint
import android.content.Context
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.speech.tts.TextToSpeech
import android.speech.tts.UtteranceProgressListener
import android.util.Log
import com.amap.api.navi.AMapNavi
import com.amap.api.navi.TTSPlayListener
import com.amap.api.navi.enums.BroadcastMode
import io.github.pathgao.s3gate.core.nav.VoiceFocus
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import java.util.Locale

/**
 * 导航语音（G4）。两种出声方式二选一：
 * - 高德自带：高德 SDK 自己念（setUseInnerVoice(true)），我们只听它的开始、结束（TTSPlayListener）来管音乐；
 * - 系统语音：高德把要念的话交给我们（onGetNavigationText），用手机的 TextToSpeech 念，声音标成「导航提示」。
 * 念的时候要音频焦点：「压低」= 短暂、可压低（多数播放器自动把音量压下去），「暂停」= 短暂独占（播放器暂停，念完自己恢复）。
 * 头盔蓝牙耳机：离上次出声超过 5 秒先垫 300 毫秒静音，等耳机的音频链路醒过来（[VoiceFocus.warmup]）；打电话时不念。
 * 系统语音起不来（没装引擎、没有中文）时这次改用高德自带，界面写原因。全部在主线程
 */
@SuppressLint("StaticFieldLeak")  // 只存 applicationContext
object NavVoice {
    enum class Engine(val label: String) { OFF("关"), AMAP("地图语音"), SYSTEM("系统语音") }
    enum class Music(val label: String) { DUCK("压低"), PAUSE("暂停") }

    /** [muted]：图形导航页的「静音」，只管这次（不存），选的出声方式不变 */
    data class Ui(val engine: Engine = Engine.OFF, val music: Music = Music.DUCK, val detail: Boolean = true, val status: String? = null,
                  val muted: Boolean = false)

    private val _ui = MutableStateFlow(Ui())
    val ui: StateFlow<Ui> = _ui.asStateFlow()

    private lateinit var ctx: Context
    private val main = Handler(Looper.getMainLooper())
    private var navi: AMapNavi? = null
    private var tts: TextToSpeech? = null
    private var ttsReady = false
    /** 系统语音这次起不来，改用高德自带 */
    private var ttsBroken = false
    private var seq = 0
    private var lastText: String? = null
    private var lastTextAt = 0L

    private val attrs = AudioAttributes.Builder()
        .setUsage(AudioAttributes.USAGE_ASSISTANCE_NAVIGATION_GUIDANCE)
        .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH).build()
    private var focusReq: AudioFocusRequest? = null
    private val focus = VoiceFocus(request = ::requestFocus, abandon = ::abandonFocus)

    fun init(c: Context) {
        if (::ctx.isInitialized) return
        ctx = c.applicationContext
        val p = prefs()
        _ui.value = Ui(
            engine = runCatching { Engine.valueOf(p.getString("engine", Engine.OFF.name)!!) }.getOrDefault(Engine.OFF),
            music = runCatching { Music.valueOf(p.getString("music", Music.DUCK.name)!!) }.getOrDefault(Music.DUCK),
            detail = p.getBoolean("detail", true),
        )
    }

    fun setEngine(e: Engine) = main.post {
        prefs().edit().putString("engine", e.name).apply()
        ttsBroken = false
        _ui.value = _ui.value.copy(engine = e, status = null)
        apply()
    }

    /** 图形导航页的静音开关：静音时两种出声方式都不念，取消后照原来的方式念 */
    fun setMuted(on: Boolean) = main.post {
        _ui.value = _ui.value.copy(muted = on)
        apply()
    }

    fun setMusic(m: Music) = main.post {
        prefs().edit().putString("music", m.name).apply()
        _ui.value = _ui.value.copy(music = m)
    }

    fun setDetail(d: Boolean) = main.post {
        prefs().edit().putBoolean("detail", d).apply()
        _ui.value = _ui.value.copy(detail = d)
        apply()
    }

    /** 高德引擎建好时调（主线程） */
    internal fun attach(n: AMapNavi) {
        if (navi === n) { apply(); return }
        navi = n
        n.addTTSPlayListener(amapPlay)
        apply()
    }

    internal fun detach() {
        navi?.let { runCatching { it.removeTTSPlayListener(amapPlay) } }
        navi = null
        stopSpeaking()
    }

    /** 导航结束：停念、还焦点；图形导航页的静音只管这一趟，跟着清掉 */
    internal fun stopSpeaking() {
        tts?.stop()
        focus.reset()
        if (_ui.value.muted) { _ui.value = _ui.value.copy(muted = false); apply() }
    }

    /** 高德给的播报文字（`onGetNavigationText`）。只有选了系统语音才念 */
    internal fun onText(text: String?) {
        if (text.isNullOrBlank() || effective() != Engine.SYSTEM) return
        val now = SystemClock.elapsedRealtime()
        // 两个重载都可能回调同一句：1 秒内同一句只念一次
        if (text == lastText && now - lastTextAt < 1_000) return
        lastText = text; lastTextAt = now
        speak(text)
    }

    private fun effective(): Engine = if (_ui.value.muted) Engine.OFF else _ui.value.engine.let { if (it == Engine.SYSTEM && ttsBroken) Engine.AMAP else it }

    /** 设置 → 高德：自带语音开关、详细 / 简洁 */
    private fun apply() {
        val e = effective()
        navi?.let { n ->
            runCatching { n.setUseInnerVoice(e == Engine.AMAP, false) }
            runCatching { n.setBroadcastMode(if (_ui.value.detail) BroadcastMode.DETAIL else BroadcastMode.CONCISE) }
        }
        if (e == Engine.SYSTEM) ensureTts() else { tts?.stop(); focus.reset() }
    }

    private fun ensureTts() {
        if (tts != null) return
        tts = TextToSpeech(ctx) { st ->
            main.post {
                val t = tts ?: return@post
                val lang = if (st == TextToSpeech.SUCCESS) t.setLanguage(Locale.CHINA) else TextToSpeech.ERROR
                if (st != TextToSpeech.SUCCESS || lang == TextToSpeech.LANG_MISSING_DATA || lang == TextToSpeech.LANG_NOT_SUPPORTED) {
                    ttsBroken = true
                    _ui.value = _ui.value.copy(status = if (st != TextToSpeech.SUCCESS) "手机的系统语音起不来，这次改用地图语音"
                        else "手机的系统语音没有中文，这次改用地图语音（系统设置里装中文语音包）")
                    t.shutdown(); tts = null
                    apply()
                    return@post
                }
                t.setAudioAttributes(attrs)
                t.setOnUtteranceProgressListener(progress)
                ttsReady = true
                _ui.value = _ui.value.copy(status = null)
            }
        }
    }

    private fun speak(text: String) {
        val t = tts ?: return
        if (!ttsReady) return
        if (inCall()) return
        val now = SystemClock.elapsedRealtime()
        if (focus.warmup(now)) t.playSilentUtterance(WARMUP_MS, TextToSpeech.QUEUE_ADD, "w${seq++}")
        val id = "s${seq++}"
        focus.start(now)
        if (t.speak(text, TextToSpeech.QUEUE_ADD, null, id) != TextToSpeech.SUCCESS) { ended(id); return }
        // 引擎万一不回调结束：按字数给个上限，到点当念完，音乐不会一直压着
        main.postDelayed({ ended(id) }, 15_000L + text.length * 400L)
    }

    private val progress = object : UtteranceProgressListener() {
        override fun onStart(id: String) {}
        override fun onDone(id: String) { main.post { ended(id) } }
        @Deprecated("Deprecated in Java") override fun onError(id: String) { main.post { ended(id) } }
        override fun onError(id: String, code: Int) { main.post { ended(id) } }
        override fun onStop(id: String, interrupted: Boolean) { main.post { ended(id) } }
    }

    /** 每句只结束一次（回调、超时谁先到算谁） */
    private val done = LinkedHashSet<String>()
    private fun ended(id: String) {
        if (!id.startsWith("s") || !done.add(id)) return
        if (done.size > 64) done.remove(done.first())
        val now = SystemClock.elapsedRealtime()
        focus.end(now)
        main.postDelayed({ focus.tick(SystemClock.elapsedRealtime()) }, focus.holdMs + 20)
    }

    /** 高德自带语音念的时候也要焦点 */
    private val amapPlay = object : TTSPlayListener {
        override fun onPlayStart(s: String?) { main.post { if (effective() == Engine.AMAP) focus.start(SystemClock.elapsedRealtime()) } }
        override fun onPlayEnd(s: String?) {
            main.post {
                if (!focus.holding) return@post
                focus.end(SystemClock.elapsedRealtime())
                main.postDelayed({ focus.tick(SystemClock.elapsedRealtime()) }, focus.holdMs + 20)
            }
        }
    }

    private fun am() = ctx.getSystemService(AudioManager::class.java)

    private fun inCall() = am().mode.let { it == AudioManager.MODE_IN_CALL || it == AudioManager.MODE_IN_COMMUNICATION }

    private fun requestFocus(): Boolean {
        val gain = if (_ui.value.music == Music.PAUSE) AudioManager.AUDIOFOCUS_GAIN_TRANSIENT else AudioManager.AUDIOFOCUS_GAIN_TRANSIENT_MAY_DUCK
        val r = AudioFocusRequest.Builder(gain).setAudioAttributes(attrs).setOnAudioFocusChangeListener { }.build()
        focusReq = r
        val ok = am().requestAudioFocus(r) == AudioManager.AUDIOFOCUS_REQUEST_GRANTED
        if (!ok) Log.i(TAG, "播报没拿到音频焦点（多半在通话），音乐不压")
        return ok
    }

    private fun abandonFocus() {
        focusReq?.let { am().abandonAudioFocusRequest(it) }
        focusReq = null
    }

    private fun prefs() = ctx.getSharedPreferences("navvoice", Context.MODE_PRIVATE)

    private const val WARMUP_MS = 300L
    private const val TAG = "S3GateVoice"
}
