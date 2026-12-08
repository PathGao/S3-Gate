package io.github.pathgao.s3gate.link.ble

import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.delay
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withTimeoutOrNull

/**
 * ANDROID 4.2：安卓同一时刻只允许一个未完成的 GATT 操作。所有操作经 [run] 串行执行：
 * 发出 → 等回调里的 [complete] → 下一个。发出时返回 BUSY 的退避 5 ms 重试；回调 [timeoutMs] 不来按 [TIMEOUT] 失败，
 * 调用方据此断开重连。回调线程只调 [complete]，不做别的事。
 */
class GattQueue(private val timeoutMs: Long = 2_000) {
    private val mutex = Mutex()
    @Volatile private var pending: CompletableDeferred<Int>? = null

    /**
     * [start] 发出操作，返回 [STARTED]、[BUSY]，或发不出去时的错误码（原样返回给调用方）。
     * 返回回调给的状态（0 为成功）。
     */
    suspend fun run(start: () -> Int): Int = mutex.withLock { attempt(start) }

    private suspend fun attempt(start: () -> Int): Int {
        while (true) {
            val done = CompletableDeferred<Int>()
            pending = done
            when (val s = start()) {
                STARTED -> return (withTimeoutOrNull(timeoutMs) { done.await() } ?: TIMEOUT).also { pending = null }
                BUSY -> delay(BUSY_RETRY_MS)
                else -> { pending = null; return s }
            }
        }
    }

    /** GATT 回调里调用，可在任意线程。 */
    fun complete(status: Int) { pending?.complete(status) }

    companion object {
        const val STARTED = 0
        /** 与 BluetoothStatusCodes.ERROR_GATT_WRITE_REQUEST_BUSY 同值 */
        const val BUSY = 201
        const val TIMEOUT = -1
        const val BUSY_RETRY_MS = 5L
    }
}
