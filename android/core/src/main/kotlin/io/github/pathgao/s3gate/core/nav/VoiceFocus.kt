package io.github.pathgao.s3gate.core.nav

/**
 * 导航播报的音频焦点（G4）：第一句开始时要焦点（音乐压低或暂停），最后一句念完再等 [holdMs] 才还，
 * 连着几句（含前面垫的那段静音）之间音乐不会忽大忽小。
 * [warmup]：离上次出声超过 [idleMs]，先垫一小段静音再念。蓝牙耳机（头盔）没声音时会关掉音频链路，
 * 重新打开要几百毫秒，不垫的话第一个字会被吃掉。纯逻辑，时间由调用方给
 */
class VoiceFocus(
    private val request: () -> Boolean,
    private val abandon: () -> Unit,
    val holdMs: Long = 600,
    private val idleMs: Long = 5_000,
) {
    private var playing = 0
    private var held = false
    private var releaseAt = -1L
    private var lastEnd = -1L

    val holding get() = held

    fun start(t: Long) {
        playing++
        releaseAt = -1
        if (!held) held = request()
    }

    fun end(t: Long) {
        if (playing > 0) playing--
        lastEnd = t
        if (playing == 0 && held) releaseAt = t + holdMs
    }

    /** 到点还焦点；返回是否还了 */
    fun tick(t: Long): Boolean {
        if (held && playing == 0 && releaseAt >= 0 && t >= releaseAt) {
            abandon(); held = false; releaseAt = -1
            return true
        }
        return false
    }

    fun warmup(t: Long) = !held && playing == 0 && (lastEnd < 0 || t - lastEnd > idleMs)

    /** 引擎关了、换了：有焦点马上还 */
    fun reset() {
        if (held) abandon()
        held = false; playing = 0; releaseAt = -1
    }
}
