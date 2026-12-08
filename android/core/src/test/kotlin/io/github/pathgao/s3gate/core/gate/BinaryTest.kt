package io.github.pathgao.s3gate.core.gate

import io.github.pathgao.s3gate.core.gate.bulk.Bulk
import io.github.pathgao.s3gate.core.gate.bulk.BulkTracker
import io.github.pathgao.s3gate.core.gate.img.Gray4
import io.github.pathgao.s3gate.core.gate.img.TextImagePackets
import io.github.pathgao.s3gate.core.gate.link.GateTxQueue
import io.github.pathgao.s3gate.core.gate.proto.GateCodec
import io.github.pathgao.s3gate.core.gate.proto.GateIn
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertNull
import kotlin.test.assertTrue

class BinaryTest {
    @Test fun gray4PackAndSplit() {
        val w = 301; val h = 40
        val a = IntArray(w * h) { if ((it % w) % 7 == 0) 255 else if (it % 3 == 0) 128 else 0 }
        val g = Gray4.pack(w, h, a)
        assertEquals(151 * 40, g.data.size)
        assertEquals(15, Gray4.px(g, 0, 0)); assertEquals(0, Gray4.px(g, 1, 0)); assertEquals(15, Gray4.px(g, 7, 3))
        val parts = TextImagePackets.split(12, 5, g, 517)!!
        assertEquals((g.data.size + 489) / 490, parts.size)
        // 头：'B'、栏、编号、片号、总片数、宽、高、偏移
        val p1 = parts[1]
        assertEquals('B'.code.toByte(), p1[0]); assertEquals(12, p1[1].toInt()); assertEquals(5, p1[2].toInt())
        assertEquals(1, p1[3].toInt()); assertEquals(parts.size, p1[4].toInt())
        assertEquals(301, (p1[5].toInt() and 0xFF) or (p1[6].toInt() and 0xFF shl 8)); assertEquals(40, p1[7].toInt())
        assertEquals(490, (p1[8].toInt() and 0xFF) or (p1[9].toInt() and 0xFF shl 8))
        // 拼回去和原图一样
        val back = parts.flatMap { it.drop(10) }.toByteArray()
        assertContentEquals(g.data, back)
        // MTU 23：不发
        assertNull(TextImagePackets.split(0, 0, g, 23))
        assertEquals("[B 12 5 301x40 \"张\\\"三\\n李\"]", TextImagePackets.summary(12, 5, g, "张\"三\n李"))
        assertEquals("[B 2 9 clear]", TextImagePackets.summary(2, 9, null, ""))
        assertEquals(10, TextImagePackets.clear(3, 1).size)
    }

    @Test fun rasterRleRoundTrip() {
        val w = 300; val h = 200
        val px = ByteArray(w * h) { i -> val x = i % w; val y = i / w; (if (x in 140..150) 1 else if (y > 150) 3 else if ((x / 40 + y / 40) % 5 == 0) 2 else 0).toByte() }
        val p = Bulk.raster(0x1235, -600, 400, w, h, 2000, px)
        assertEquals(0x35, p[0].toInt()); assertEquals(0x12, p[1].toInt())
        assertContentEquals(px, Bulk.unRle(p, 16, w * h))
        assertTrue(p.size < px.size / 5, "RLE 太大：${p.size}")
        // 一行 300 个同色：271 + 29
        val flat = Bulk.raster(1, 0, 0, 300, 1, 2000, ByteArray(300))
        assertEquals(listOf(0xF0, 271 - 16, 0xF0, 29 - 16), flat.drop(16).map { it.toInt() and 0xFF })
    }

    @Test fun bulkSplitAndTracker() {
        val pay = ByteArray(10_000) { it.toByte() }
        val parts = Bulk.split(3, 7, pay, 517)!!
        assertEquals((10_000 + 484) / 485, parts.size)
        val last = parts.last()
        assertEquals('M'.code.toByte(), last[0]); assertEquals(3, last[1].toInt()); assertEquals(7, last[2].toInt())
        assertEquals(parts.size - 1, (last[5].toInt() and 0xFF) or (last[6].toInt() and 0xFF shl 8))
        assertContentEquals(pay, parts.flatMap { it.drop(15) }.toByteArray())
        assertNull(Bulk.split(3, 0, pay, 100))   // MTU 太小
        val tr = BulkTracker()
        val id = tr.add(3, pay, 0)
        assertEquals(0, id)
        assertTrue(tr.due(7_999).isEmpty())
        assertEquals(1, tr.due(8_000).size)
        tr.onAck(3, id)
        assertTrue(tr.due(20_000).isEmpty())
        assertEquals(1, tr.add(3, pay, 21_000))
        assertEquals(GateIn.BulkAck(3, 1), GateCodec.parse("K,3,1"))
    }

    @Test fun routePayload() {
        val p = Bulk.route(0x1235, listOf(0 to 0, 100 to 50, 100 to -40_000), listOf(Bulk.RouteLight(100, 50, 1, 0)))
        // 第二段 4 万米超过 i16：中间插 1 个点，共 4 点
        assertEquals(4, (p[10].toInt() and 0xFF) or (p[11].toInt() and 0xFF shl 8))
        assertEquals(2 + 8 + 2 + 3 * 4 + 2 + 11, p.size)
        assertEquals(3, Bulk.simplify(listOf(0 to 0, 50 to 1, 100 to 0, 100 to 100)).size)
    }

    @Test fun queueKeepsImageOrderAndDropsStale() {
        val q = GateTxQueue()
        q.sendBinary(byteArrayOf(1), "B12", "[B 12 0 …]")
        q.sendBinary(byteArrayOf(2), "B12", null)
        q.dropBinary("B12")
        q.sendBinary(byteArrayOf(3), "B12", "[B 12 1 …]")
        q.sendBinary(byteArrayOf(4), "B13", "[B 13 1 …]")
        q.sendTextAfterBinary("#SN,1,1,0")
        q.sendText("#v,30")
        assertEquals("#v,30", q.next()!!.decodeToString())
        assertContentEquals(byteArrayOf(3), q.next()); assertEquals("[B 12 1 …]", q.lastSummary)
        assertContentEquals(byteArrayOf(4), q.next())
        assertEquals("#SN,1,1,0", q.next()!!.decodeToString()); assertEquals("#SN,1,1,0", q.lastText)
        assertNull(q.next())
        assertEquals("#WXRESET", GateTxQueue.classOf("#WXRESET"))
        assertEquals("#W", GateTxQueue.classOf("#W,1,2"))
    }

    @Test fun touchNotifications() {
        assertEquals(GateIn.AnswerCall, GateCodec.parse("T,A"))
        assertEquals(GateIn.WeatherWanted, GateCodec.parse("T,W"))
        assertEquals(GateIn.MusicQuery, GateCodec.parse("T,M,Q"))
        assertEquals(GateIn.MusicKey('N'), GateCodec.parse("T,M,N,300,380,2"))
        assertTrue(GateCodec.parse("T,M,H,1,2,0") is GateIn.Other)
        assertTrue(GateCodec.parse("T,P,10,20") is GateIn.Other)
    }
}
