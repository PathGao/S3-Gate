package io.github.pathgao.s3gate.core.gate

import io.github.pathgao.s3gate.core.gate.bulk.Bulk
import io.github.pathgao.s3gate.core.gate.bulk.BulkTracker
import io.github.pathgao.s3gate.core.gate.link.GateTxQueue
import io.github.pathgao.s3gate.core.gate.proto.Caps
import io.github.pathgao.s3gate.core.gate.proto.GateCodec
import io.github.pathgao.s3gate.core.gate.proto.GateIn
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** 'M' 缺片回报 `G,MN`（能力位 17，协议 2.15）：解析、只补缺的片、对不上留给 8 秒整份重发 */
class BulkMissTest {
    @Test fun parseRanges() {
        // 固件 bulk_miss_fmt 的样子（test/test_bulk_ack.c 同一条）
        assertEquals(GateIn.BulkMissing(5, 200, 10, listOf(2, 5, 6, 7, 9)), GateCodec.parse("G,MN,5,200,10,2,5-7,9"))
        assertEquals(GateIn.BulkMissing(2, 1, 4, listOf(0, 3)), GateCodec.parse("G,MN,2,1,4,0,3"))
        // 不合法：没有缺片、片号越界、倒着的段、片数 0 —— 当不认识的通知
        listOf("G,MN,5,200,10", "G,MN,5,200,10,10", "G,MN,5,200,10,7-5", "G,MN,5,200,0,0", "G,MN,0,1,4,1", "G,MN,3,x,4,1")
            .forEach { assertTrue(GateCodec.parse(it) is GateIn.Other, it) }
    }

    @Test fun capBit() {
        val h = GateCodec.parse("G,H,1,0.4.0,1,3,0,12,3c0ef,15/8/62") as GateIn.Hello
        assertTrue(h.has(Caps.BULK_MISS)); assertTrue(h.has(Caps.SPECTRUM))
        val old = GateCodec.parse("G,H,1,0.4.0,1,3,0,12,1c0ef,15/8/62") as GateIn.Hello
        assertFalse(old.has(Caps.BULK_MISS))   // 老固件：只有 8 秒整份重发
    }

    @Test fun repairSendsOnlyMissingChunks() {
        val payload = ByteArray(5000) { (it * 7).toByte() }
        val tr = BulkTracker()
        val id = tr.add(3, payload, 0)
        val all = Bulk.split(3, id, payload, 517)!!
        assertEquals(11, all.size)
        val (p, c) = tr.repair(3, id, all.size, listOf(2, 9, 9), 517, 1_000)!!
        assertEquals(3, p.type)
        assertEquals(2, c.size)
        assertContentEquals(all[2], c[0]); assertContentEquals(all[9], c[1])
        // 刚补过：8 秒整份重发从补的时候算
        assertTrue(tr.due(8_500).isEmpty())
        assertEquals(1, tr.due(9_000).size)
    }

    @Test fun repairIgnoresStaleOrMismatched() {
        val payload = ByteArray(3000) { it.toByte() }
        val tr = BulkTracker()
        val id = tr.add(5, payload, 0)
        val parts = Bulk.split(5, id, payload, 517)!!.size
        assertNull(tr.repair(5, (id + 1) and 0xFF, parts, listOf(0), 517, 10))   // 编号旧了 / 不是这一份
        assertNull(tr.repair(2, id, parts, listOf(0), 517, 10))                   // 这一类型没发过
        assertNull(tr.repair(5, id, parts + 1, listOf(0), 517, 10))               // 片数对不上（MTU 变过）
        assertNull(tr.repair(5, id, parts, listOf(parts + 3), 517, 10))           // 没有能补的片
        tr.onAck(5, id)
        assertNull(tr.repair(5, id, parts, listOf(0), 517, 10))                   // 已经回过 K
    }

    @Test fun queueKnowsUnsentChunks() {
        val q = GateTxQueue()
        assertFalse(q.hasBinary("M3"))
        q.sendBinary(byteArrayOf(1), "M3")
        assertTrue(q.hasBinary("M3")); assertFalse(q.hasBinary("M5"))
        q.next()
        assertFalse(q.hasBinary("M3"))   // 原来那一轮发完了才补缺片
    }
}
