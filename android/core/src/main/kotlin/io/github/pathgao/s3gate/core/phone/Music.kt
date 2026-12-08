package io.github.pathgao.s3gate.core.phone

import io.github.pathgao.s3gate.core.gate.proto.MotoNav

/** 手机上当前播放器的状态（MediaSession） */
data class MusicNow(val have: Boolean, val playing: Boolean, val title: String?, val artist: String?)

/**
 * 音乐（协议 2.10）：状态变了发 `#Z` 和栏 5 歌名、6 歌手；仪表 `T,M,Q` 时全部重发；按键回 `#ZACK`。
 */
class MusicFeed {
    private var last: MusicNow? = null

    /** 状态变了的输出：(文字, 栏→文字（null 清空）) */
    fun update(m: MusicNow, force: Boolean = false): Pair<String?, Map<Int, String?>> {
        val p = last
        last = m
        val msg = if (force || p == null || p.have != m.have || p.playing != m.playing) MotoNav.music(m.have, m.playing) else null
        val imgs = mutableMapOf<Int, String?>()
        if (force || p?.title != m.title) imgs[MotoNav.Slot.SONG] = m.title?.takeIf { it.isNotBlank() }
        if (force || p?.artist != m.artist) imgs[MotoNav.Slot.ARTIST] = m.artist?.takeIf { it.isNotBlank() }
        return msg to imgs
    }

    val now get() = last

    companion object {
        /** 按键结果 → `#ZACK`：有会话且调用成功 3、没变化 4、没有播放器 5（2 = 已收到，按下就回） */
        fun ack(have: Boolean, changed: Boolean?): String = MotoNav.musicAck(when { !have -> 5; changed == true -> 3; else -> 4 })
    }
}
