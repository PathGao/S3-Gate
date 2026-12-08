package io.github.pathgao.s3gate.core.gate

import io.github.pathgao.s3gate.core.gate.link.GateTxQueue
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNull
import kotlin.test.assertTrue

class GateTxQueueTest {
    private fun GateTxQueue.drain() = generateSequence { next() }.map { String(it) }.toList()

    @Test fun classes() {
        assertEquals("#SM", GateTxQueue.classOf("#SM,1"))
        assertEquals("#SH", GateTxQueue.classOf("#SH,1,0.1.0"))
        assertEquals("#SK,br", GateTxQueue.classOf("#SK,br,50"))
        assertEquals("#SK?", GateTxQueue.classOf("#SK?"))   // 查询自成一类，不和改值的 #SK 互相顶掉
        assertEquals("#SB,hr", GateTxQueue.classOf("#SB,hr,AA:BB:CC:DD:EE:FF"))
        assertEquals("#TM", GateTxQueue.classOf("#TM,1796500000,480"))
        assertEquals("#v", GateTxQueue.classOf("#v,23"))
        assertEquals("#D", GateTxQueue.classOf("#D37"))
        assertEquals("P", GateTxQueue.classOf("P"))
        assertEquals("NAV", GateTxQueue.classOf("3,120"))
        assertEquals("NAV", GateTxQueue.classOf("C"))
    }

    @Test fun sameClassReplacedInPlace() {
        val q = GateTxQueue()
        q.sendText("#TM,1,480"); q.sendText("#SM,1"); q.sendText("#SM,2"); q.sendText("#TM,2,480")
        assertEquals(listOf("#TM,2,480", "#SM,2"), q.drain())
    }

    @Test fun differentSettingKeysDoNotReplace() {
        val q = GateTxQueue()
        q.sendText("#SK,br,50"); q.sendText("#SK,vol,30"); q.sendText("#SK,br,60")
        assertEquals(listOf("#SK,br,60", "#SK,vol,30"), q.drain())
    }

    @Test fun queriesAndPerDialPalettes() {
        val q = GateTxQueue()
        q.sendText("#SK?"); q.sendText("#SK,br,50"); q.sendText("#SP?"); q.sendText("#SP,1,0,1"); q.sendText("#SP,1,2,1"); q.sendText("#SP,1,0,0")
        q.sendText("#SD,1,3"); q.sendText("#SD,2,4"); q.sendText("#SD,1,5")
        assertEquals(listOf("#SK?", "#SK,br,50", "#SP?", "#SP,1,0,0", "#SP,1,2,1", "#SD,1,5", "#SD,2,4"), q.drain())
    }

    @Test fun lastTextForLog() {
        val q = GateTxQueue()
        q.sendBinary(byteArrayOf(0x42)); q.sendText("#SM,0")
        q.next(); assertEquals("#SM,0", q.lastText)
        q.next(); assertNull(q.lastText)
    }

    @Test fun textBeforeBinary() {
        val q = GateTxQueue()
        q.sendBinary(byteArrayOf(0x42, 1)); q.sendText("#SM,0")
        assertEquals("#SM,0", String(q.next()!!))
        assertEquals(listOf(0x42.toByte(), 1.toByte()), q.next()!!.toList())
        assertNull(q.next())
        assertTrue(q.isEmpty)
    }

    @Test fun capAndClear() {
        val q = GateTxQueue(maxText = 2)
        q.sendText("1,1"); q.sendText("#a,1"); q.sendText("#b,1")
        assertEquals(listOf("#a,1", "#b,1"), q.drain())
        q.sendText("#a,1"); q.sendBinary(byteArrayOf(1)); q.clear()
        assertTrue(q.isEmpty)
    }
}
