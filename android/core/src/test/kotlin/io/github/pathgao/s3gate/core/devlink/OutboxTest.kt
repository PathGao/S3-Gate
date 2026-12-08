package io.github.pathgao.s3gate.core.devlink

import java.io.File
import java.nio.file.Files
import kotlin.test.AfterTest
import kotlin.test.Test
import kotlin.test.assertEquals

class OutboxTest {
    private val dir: File = Files.createTempDirectory("outbox").toFile()
    @AfterTest fun clean() { dir.deleteRecursively() }

    private fun f(i: Int) = byteArrayOf(0x01, 1, i.toByte(), 0)
    private fun Outbox.all() = peek(Int.MAX_VALUE).map { it.bytes[2].toInt() }

    @Test fun fullDropsOldestAndCounts() {
        val o = Outbox(DirStore(dir), capacity = 3)
        (1..5).forEach { o.offer("A", f(it), persist = true) }
        assertEquals(listOf(3, 4, 5), o.all())
        assertEquals(2, o.dropped)
        // 挤掉的也从盘上删了
        assertEquals(3, dir.listFiles()!!.size)
    }

    @Test fun replayInOrderAfterRestart() {
        val a = Outbox(DirStore(dir), capacity = 100)
        (1..20).forEach { a.offer("A", f(it), persist = true) }
        a.ack(a.peek(5).last().seq)      // 前 5 帧发出去了
        // 进程重启：从盘上读回来，顺序不变；新帧排在后面
        val b = Outbox(DirStore(dir), capacity = 100)
        assertEquals((6..20).toList(), b.all())
        b.offer("A", f(21), persist = true)
        assertEquals((6..21).toList(), b.all())
        // 补发：一批一批按顺序取、确认
        val sent = mutableListOf<Int>()
        while (true) {
            val batch = b.peek(4); if (batch.isEmpty()) break
            sent += batch.map { it.bytes[2].toInt() }
            b.ack(batch.last().seq)
        }
        assertEquals((6..21).toList(), sent)
        assertEquals(0, dir.listFiles()!!.size)
    }

    @Test fun onlineFramesStayInMemoryUntilDisconnect() {
        val o = Outbox(DirStore(dir))
        o.offer("A", f(1), persist = false); o.offer("A", f(2), persist = false)
        assertEquals(0, dir.listFiles()!!.size)
        o.persistAll()                    // 断开了
        o.offer("A", f(3), persist = true)
        assertEquals(listOf(1, 2, 3), Outbox(DirStore(dir)).all())
    }

    @Test fun ackAfterDropOnlyRemovesWhatIsLeft() {
        val o = Outbox(DirStore(dir), capacity = 3)
        (1..3).forEach { o.offer("A", f(it), persist = false) }
        val inFlight = o.peek(2)          // 1、2 发出去了还没确认
        (4..5).forEach { o.offer("A", f(it), persist = false) }   // 1、2 被挤掉
        o.ack(inFlight.last().seq)
        assertEquals(listOf(3, 4, 5), o.all())
    }

    @Test fun eachFrameKeepsItsDeviceAcrossRestart() {
        // 仪表 A 的帧离线排队；用户换绑 B 后 B 也有帧。重启、补发时各自发到自己的主题
        val a = Outbox(DirStore(dir))
        a.offer("A1", f(1), persist = true); a.offer("A1", f(2), persist = true)
        a.offer("B2", f(3), persist = true)
        val b = Outbox(DirStore(dir))
        assertEquals(listOf("A1" to 1, "A1" to 2, "B2" to 3), b.peek(10).map { it.dev to it.bytes[2].toInt() })
        assertEquals(listOf("s3g/A1/up", "s3g/A1/up", "s3g/B2/up"), b.peek(10).map { Devlink.upTopic(it.dev) })
        b.ack(b.peek(10).last().seq)
        assertEquals(0, dir.listFiles()!!.size)
    }

    @Test fun oldRecordsWithoutDeviceAreDropped() {
        // 旧版本落盘的 <seq>.bin 不知道是哪台仪表的：丢掉、删文件、计入 dropped；新帧的 seq 接在它们后面
        File(dir, "%016x.bin".format(7L)).writeBytes(f(7))
        File(dir, "%016x.bin".format(8L)).writeBytes(f(8))
        val o = Outbox(DirStore(dir))
        assertEquals(0, o.size)
        assertEquals(2, o.dropped)
        assertEquals(0, dir.listFiles()!!.size)
        o.offer("A1", f(9), persist = true)
        assertEquals(9L, o.peek(1).single().seq)
        assertEquals(listOf("A1"), Outbox(DirStore(dir)).peek(10).map { it.dev })
    }
}
