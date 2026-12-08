package io.github.pathgao.s3gate.phone

import android.content.ComponentName
import android.content.Context
import android.media.MediaMetadata
import android.media.session.MediaController
import android.media.session.MediaSessionManager
import android.media.session.PlaybackState
import android.os.Handler
import android.os.Looper
import io.github.pathgao.s3gate.core.phone.MusicNow

/**
 * 音乐（协议 2.10）：读手机上正在用的播放器（MediaSession），控制上一首、播放暂停、下一首。
 * 拿别的 App 的 MediaSession 要「通知使用权」（[NoteListener]），没有时 [now] 报没有播放器。回调在主线程，[onChange] 由调用方转线程
 */
class MusicBridge(private val ctx: Context, private val onChange: (MusicNow) -> Unit) {
    private val main = Handler(Looper.getMainLooper())
    private val msm = ctx.getSystemService(MediaSessionManager::class.java)
    private val component = ComponentName(ctx, NoteListener::class.java)
    private var ctl: MediaController? = null
    private var on = false

    private val cb = object : MediaController.Callback() {
        override fun onPlaybackStateChanged(state: PlaybackState?) = push()
        override fun onMetadataChanged(metadata: MediaMetadata?) = push()
        override fun onSessionDestroyed() { pick(); push() }
    }
    private val sessions = MediaSessionManager.OnActiveSessionsChangedListener { pick(); push() }

    fun start() = main.post {
        if (on || !NoteListener.granted(ctx)) return@post
        runCatching { msm.addOnActiveSessionsChangedListener(sessions, component, main) }.onFailure { return@post }
        on = true
        pick(); push()
    }

    fun stop() = main.post {
        if (!on) return@post
        runCatching { msm.removeOnActiveSessionsChangedListener(sessions) }
        ctl?.unregisterCallback(cb); ctl = null
        on = false
    }

    /** 选正在播的那个，没有就选第一个 */
    private fun pick() {
        val list = runCatching { msm.getActiveSessions(component) }.getOrDefault(emptyList())
        val best = list.firstOrNull { it.playbackState?.state == PlaybackState.STATE_PLAYING } ?: list.firstOrNull()
        if (best?.sessionToken == ctl?.sessionToken) return
        ctl?.unregisterCallback(cb)
        ctl = best
        best?.registerCallback(cb, main)
    }

    fun now(): MusicNow {
        val c = ctl ?: return MusicNow(false, false, null, null)
        val md = c.metadata
        return MusicNow(true, c.playbackState?.state == PlaybackState.STATE_PLAYING,
            md?.getString(MediaMetadata.METADATA_KEY_TITLE), md?.getString(MediaMetadata.METADATA_KEY_ARTIST) ?: md?.getString(MediaMetadata.METADATA_KEY_ALBUM_ARTIST))
    }

    private fun push() = onChange(now())

    /** 仪表的按钮：P 上一首、T 播放暂停、N 下一首。返回有没有播放器 */
    fun key(k: Char): Boolean {
        val t = ctl?.transportControls ?: return false
        when (k) {
            'P' -> t.skipToPrevious()
            'N' -> t.skipToNext()
            'T' -> if (ctl?.playbackState?.state == PlaybackState.STATE_PLAYING) t.pause() else t.play()
            else -> return false
        }
        return true
    }
}
