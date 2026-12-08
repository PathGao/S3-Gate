package io.github.pathgao.s3gate.link.ble

/**
 * [BleGateTransport] 的两条规则，纯逻辑（时间由调用方给，毫秒）。
 *
 * 连接优先级（B7）：只在写 'M' 大块数据时要 HIGH（安卓 11.25–15 ms），最后一片写完 [HOLD_MS] 没有新的就回 BALANCED（30–50 ms）。
 * 连着的时候一直 HIGH 费电，也占着仪表核 0 的射频时间（OBD、传感器也要用）。HOLD 是为了一份接一份发时不来回切。
 *
 * 重连（B9）：第一次连接直连（autoConnect=false，快）；之后断开或连不上都用 autoConnect=true（系统在后台等仪表广播，
 * 不会 30 秒超时报 133）。断开后第一次重试等 [FIRST_RETRY_MS]，再失败才按 [RETRY_MS]。连上（订阅成功）清零。
 */
class LinkPolicy {
    var high = false; private set
    private var lastBulk = 0L
    private var fails = 0
    private var everTried = false

    /** 要写一条。是 'M' 大块数据、现在不是 HIGH 时返回 true：调用方切 HIGH */
    fun onWrite(bytes: ByteArray, now: Long): Boolean {
        if (bytes.isEmpty() || bytes[0] != 'M'.code.toByte()) return false
        lastBulk = now
        if (high) return false
        high = true
        return true
    }

    /** 定时查：HIGH 下 [HOLD_MS] 没写大块数据了，返回 true：调用方切回 BALANCED */
    fun dropDue(now: Long): Boolean {
        if (!high || now - lastBulk < HOLD_MS) return false
        high = false
        return true
    }

    /** 断开：系统那边优先级跟着连接没了，回到初始 */
    fun onDisconnected() { high = false }

    /** 订阅成功：重连计数清零 */
    fun onSubscribed() { fails = 0 }

    /** 下一次 connectGatt：等多久、用不用 autoConnect。第一次调（App 刚起来、蓝牙刚打开）立即直连 */
    fun nextConnect(): Pair<Long, Boolean> {
        if (!everTried) { everTried = true; return 0L to false }
        val wait = if (fails == 0) FIRST_RETRY_MS else RETRY_MS
        fails++
        return wait to true
    }

    /** 蓝牙关了又开：当成第一次 */
    fun restart() { everTried = false; fails = 0; high = false }

    companion object {
        const val HOLD_MS = 2_000L
        const val FIRST_RETRY_MS = 1_000L
        const val RETRY_MS = 5_000L
    }
}
