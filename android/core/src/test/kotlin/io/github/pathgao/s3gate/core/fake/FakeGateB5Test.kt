package io.github.pathgao.s3gate.core.fake

import io.github.pathgao.s3gate.core.gate.bulk.Bulk
import io.github.pathgao.s3gate.core.gate.img.Gray4
import io.github.pathgao.s3gate.core.gate.img.TextImagePackets
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNull

class FakeGateB5Test {
    @Test fun bulkAckAndImages() {
        val g = FakeGate()
        val out = mutableListOf<String>()
        g.onNotify = { out += it }
        g.subscribed(); g.receive("#SH,1,0.1.0")
        val payload = ByteArray(3000) { (it % 7).toByte() }
        Bulk.split(3, 5, payload, 247)!!.forEach(g::receiveBytes)
        assertEquals("K,3,5", out.last())
        val img = Gray4.pack(10, 4, IntArray(40) { 255 })
        TextImagePackets.split(12, 1, img, 247)!!.forEach(g::receiveBytes)
        assertEquals(10 to 4, g.images[12])
        g.receiveBytes(TextImagePackets.clear(12, 2))
        assertNull(g.images[12])
        g.receiveBytes("#SN,1,1,0".toByteArray())
        g.receiveBytes("R,120,90".toByteArray())
        assertEquals("#SN,1,1,0", g.note); assertEquals("R,120,90", g.navLast)
    }
}
