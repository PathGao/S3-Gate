package io.github.pathgao.s3gate.core.devlink

import io.github.pathgao.s3gate.core.gate.link.GateTxQueue
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertIs
import kotlin.test.assertNull
import kotlin.test.assertTrue

class DevlinkTest {
    @Test fun splitByFirstByte() {
        assertTrue(Devlink.isFrame(byteArrayOf(0x01, 2, 0, 0, 'x'.code.toByte())))
        assertTrue(Devlink.isFrame(byteArrayOf(0x01)))
        assertFalse(Devlink.isFrame("G,H,1".toByteArray()))
        assertFalse(Devlink.isFrame("U,1".toByteArray()))
        assertFalse(Devlink.isFrame(byteArrayOf(0x02, 0x01)))
        assertFalse(Devlink.isFrame(ByteArray(0)))
    }

    @Test fun downlinkAddsPrefix() {
        val r = Devlink.downlink("""{"op":"mark"}""", 517)
        assertEquals(Devlink.Down.Ok("""#DL,{"op":"mark"}"""), r)
    }

    @Test fun downlinkRejectsBadJson() {
        listOf("", "{", """{"op":"mark"""", """{"op":mark}""", """{"op":"mark"}x""", """{"a":1,}""", "[1]", "\"s\"", "1",
            """{"a":01}""", """{"a":"\q"}""", "{\"a\":\"\n\"}", """{"op":"mark"}{}""").forEach {
            assertIs<Devlink.Down.Rejected>(Devlink.downlink(it, 517), it)
        }
        listOf("""{}""", """ { "op" : "logs", "level" : 3, "tag" : "gps" } """, """{"a":[1,-2.5e3,true,false,null,{"b":"é\n"}]}""",
            """{"ssid":"咖啡"}""").forEach {
            assertIs<Devlink.Down.Ok>(Devlink.downlink(it, 517), it)
        }
    }

    @Test fun downlinkLengthLimitIsMtuMinus3() {
        // MTU 23 → 一次写 20 字节；"#DL," 占 4，JSON 最多 16 字节
        val ok = """{"op":"aaaaaaa"}"""   // 16 字节
        assertEquals(16, ok.length)
        assertIs<Devlink.Down.Ok>(Devlink.downlink(ok, 23))
        assertIs<Devlink.Down.Rejected>(Devlink.downlink("""{"op":"aaaaaaaa"}""", 23))
    }

    @Test fun downlinkCountsUtf8Bytes() {
        val j = """{"op":"咖啡啡"}"""   // 9 个 ASCII 字符 + 3 个汉字：12 个字符，UTF-8 是 9 + 9 = 18 字节
        assertEquals(12, j.length)
        assertIs<Devlink.Down.Rejected>(Devlink.downlink(j, 23))   // 4 + 18 = 22 > 20
        assertIs<Devlink.Down.Ok>(Devlink.downlink(j, 25))         // 22 ≤ 22
    }

    @Test fun wifiCommandIsValidAndEscaped() {
        val j = Devlink.wifi("my \"phone\"", "p\\a\ts")
        assertEquals("""{"op":"wifi","ssid":"my \"phone\"","pass":"p\\a\ts"}""", j)
        assertIs<Devlink.Down.Ok>(Devlink.downlink(j, 517))
    }

    @Test fun deviceIdFromBleName() {
        assertEquals("1A2B", Devlink.deviceId("S3-Gate-1A2B"))
        assertEquals("FA4E", Devlink.deviceId("S3-Gate-FA4E（假仪表）"))
        assertNull(Devlink.deviceId("Polar H10"))
        assertNull(Devlink.deviceId("S3-Gate-"))
        assertNull(Devlink.deviceId(null))
        assertEquals("s3g/1A2B/up", Devlink.upTopic("1A2B"))
    }

    @Test fun pinNormalized() {
        val hex = "AB".repeat(32)
        assertEquals("ab".repeat(32), Devlink.normalizePin(hex.chunked(2).joinToString(":")))
        assertEquals("", Devlink.normalizePin("  "))
        assertNull(Devlink.normalizePin("ab:cd"))
        assertNull(Devlink.normalizePin("zz".repeat(32)))
    }

    @Test fun devlinkCommandsAreNeverMerged() {
        val q = GateTxQueue()
        // GateSession.sendRaw 用 merge = false 排队
        q.sendText("""#DL,{"op":"wifi"}""", merge = false); q.sendText("#SM,1"); q.sendText("""#DL,{"op":"ota"}""", merge = false); q.sendText("#SM,2")
        val out = generateSequence { q.next() }.map { String(it) }.toList()
        assertEquals(listOf("""#DL,{"op":"wifi"}""", "#SM,2", """#DL,{"op":"ota"}"""), out)
    }
}
