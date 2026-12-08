package io.github.pathgao.s3gate.core.gate.log

import java.time.ZoneId
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

class ProtoLogTest {
    private val utc = ZoneId.of("UTC")

    @Test fun exportFormatIsReplayable() {
        val log = ProtoLog()
        log.add(12 * 3_600_000L + 50, true, "#TM,1796500000,480")
        log.add(12 * 3_600_000L + 120, false, "G,H,1,0.4.0,0,0,0,0,cb,15/8/62")
        log.addBinary(12 * 3_600_000L + 1510, true, byteArrayOf('B'.code.toByte(), 0, 1, 2))
        val lines = ProtoLog.export(log.snapshot(), utc, listOf("App 0.2.0")).lines()
        assertTrue(lines[0].startsWith(";") && lines[1].startsWith(";"))
        assertEquals("; App 0.2.0", lines[2])
        // 和 tools/preview.sh --replay 读的一样：时间 方向 文本
        assertEquals("12:00:00.050 > #TM,1796500000,480", lines[3])
        assertEquals("12:00:00.120 < G,H,1,0.4.0,0,0,0,0,cb,15/8/62", lines[4])
        assertEquals("12:00:01.510 > [二进制 B 4 字节]", lines[5])
    }

    @Test fun ringKeepsLatest() {
        val log = ProtoLog(capacity = 3)
        repeat(5) { log.add(it.toLong(), true, "#v,$it") }
        assertEquals(listOf("#v,2", "#v,3", "#v,4"), log.snapshot().map { it.text })
        assertEquals(5L, log.version)
        log.add(9, false, "a\nb")
        assertEquals("a b", log.snapshot().last().text, "一行一条")
        log.clear(); assertEquals(0, log.size)
    }
}
