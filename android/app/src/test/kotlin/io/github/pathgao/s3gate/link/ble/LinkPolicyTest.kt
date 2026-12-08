package io.github.pathgao.s3gate.link.ble

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

/** B7 连接优先级、B9 重连等待（[LinkPolicy]） */
class LinkPolicyTest {
    private val bulk = byteArrayOf('M'.code.toByte(), 3, 1)
    private val text = "#v,30".toByteArray()

    @Test fun highOnlyWhileBulk() {
        val p = LinkPolicy()
        assertFalse(p.onWrite(text, 0))          // 文字不切
        assertTrue(p.onWrite(bulk, 100))         // 第一片：切 HIGH
        assertFalse(p.onWrite(bulk, 150))        // 已经 HIGH
        assertFalse(p.dropDue(1_000))            // 还在发
        p.onWrite(text, 1_500)                   // 中间夹文字不续 HIGH
        assertFalse(p.dropDue(2_100))            // 最后一片 150 ms，不到 2 秒
        assertTrue(p.dropDue(2_150))             // 发完 2 秒：回 BALANCED
        assertFalse(p.high)
        assertFalse(p.dropDue(9_000))
        assertTrue(p.onWrite(bulk, 9_100))       // 下一份再切
        p.onDisconnected()
        assertFalse(p.high)
        assertTrue(p.onWrite(bulk, 9_200))       // 重连后重新要
    }

    @Test fun firstDirectThenAutoConnect() {
        val p = LinkPolicy()
        assertEquals(0L to false, p.nextConnect())                          // 第一次直连
        assertEquals(LinkPolicy.FIRST_RETRY_MS to true, p.nextConnect())    // 断开：1 秒后 autoConnect
        assertEquals(LinkPolicy.RETRY_MS to true, p.nextConnect())          // 还连不上：5 秒
        p.onSubscribed()
        assertEquals(LinkPolicy.FIRST_RETRY_MS to true, p.nextConnect())    // 连上过又断：又从 1 秒开始
        p.restart()                                                         // 蓝牙关了又开
        assertEquals(0L to false, p.nextConnect())
    }
}
