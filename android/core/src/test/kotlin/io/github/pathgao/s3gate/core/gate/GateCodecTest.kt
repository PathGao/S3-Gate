package io.github.pathgao.s3gate.core.gate

import io.github.pathgao.s3gate.core.gate.proto.Caps
import io.github.pathgao.s3gate.core.gate.proto.GateCodec
import io.github.pathgao.s3gate.core.gate.proto.GateIn
import io.github.pathgao.s3gate.core.gate.proto.Mode
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertTrue

class GateCodecTest {
    @Test fun encodeClock() {
        // MotoNav 协议 2.17 的例子
        assertEquals("#TM,1796500000,480", GateCodec.clock(1796500000, 480))
        assertEquals("#TM,0,-840", GateCodec.clock(0, -840))
        assertFailsWith<IllegalArgumentException> { GateCodec.clock(0, 900) }
    }

    @Test fun encodeHelloAndMode() {
        assertEquals("#SH,1,0.1.0", GateCodec.hello("0.1.0"))
        assertFailsWith<IllegalArgumentException> { GateCodec.hello("0,1") }
        assertEquals("#SM,0", GateCodec.mode(Mode.MOTO))
        assertEquals("#SM,1", GateCodec.mode(Mode.BIKE))
        assertEquals("#SM,2", GateCodec.mode(Mode.CAR))
    }

    @Test fun parseVerifiedAndAck() {
        assertEquals(GateIn.Verified, GateCodec.parse("U,1"))
        assertEquals(GateIn.Verified, GateCodec.parse(" U,1\r\n"))
        assertEquals(GateIn.BulkAck(3, 17), GateCodec.parse("K,3,17"))
    }

    @Test fun parseBattery() {
        assertEquals(GateIn.Battery(76, false, true, 3950), GateCodec.parse("V,76,0,1,3950"))
        // -1 = 没有电池 / 没有读数
        assertEquals(GateIn.Battery(null, true, true, null), GateCodec.parse("V,-1,1,1,-1"))
        assertTrue(GateCodec.parse("V,120,0,0,3900") is GateIn.Other)
        assertTrue(GateCodec.parse("V,50,2,0,3900") is GateIn.Other)
    }

    @Test fun parseHello() {
        // 格式和固件 main/s3ext.c s3ext_fmt_hello 一致："G,H,%d,%s,%d,%d,%d,%d,%x,%d/%d/%d"
        val h = GateCodec.parse("G,H,1,0.4.0-3-gabc,1,3,0,12,c9,30/25/38") as GateIn.Hello
        assertEquals(1, h.proto)
        assertEquals("0.4.0-3-gabc", h.firmware)
        assertEquals(Mode.BIKE, h.mode)
        assertEquals(listOf(3, 0, 12), h.dials)
        assertEquals(0xc9, h.caps)
        assertEquals(listOf(30, 25, 38), h.dialCounts)
        assertTrue(h.has(Caps.SETTINGS) && h.has(Caps.SUBSCRIBE) && h.has(Caps.MODEL) && h.has(Caps.CLIMB))
        assertTrue(!h.has(Caps.OBD))
    }

    @Test fun classFramesNegotiation() {
        // 能力位 15：新固件 c0ef 发 fmt 2；上一版固件 40ef 只有全彩（14），发 fmt 1
        val now = GateCodec.parse("G,H,1,0.4.0,0,0,0,0,c0ef,15/9/71") as GateIn.Hello
        assertTrue(now.has(Caps.MAP_FC) && now.has(Caps.MAP_CLS))
        val prev = GateCodec.parse("G,H,1,0.4.0,0,0,0,0,40ef,15/9/71") as GateIn.Hello
        assertTrue(prev.has(Caps.MAP_FC) && !prev.has(Caps.MAP_CLS))
        assertEquals(GateIn.MapWanted, GateCodec.parse("G,MR"))
        assertTrue(GateCodec.parse("G,MR,1") !is GateIn.MapWanted)
    }

    @Test fun helloFirmwareMayContainComma() {
        val h = GateCodec.parse("G,H,1,v1,rc2,0,0,0,0,1,4/4/4") as GateIn.Hello
        assertEquals("v1,rc2", h.firmware)
        assertEquals(Mode.MOTO, h.mode)
    }

    @Test fun parseModeAndDial() {
        assertEquals(GateIn.ModeIs(Mode.CAR), GateCodec.parse("G,M,2"))
        assertEquals(GateIn.DialIs(Mode.BIKE, 7), GateCodec.parse("G,D,1,7"))
    }

    @Test fun malformedIsOther() {
        listOf("", "U,0", "G,M,3", "G,M", "G,H,1,fw,0,0,0", "G,H,1,fw,5,0,0,0,1,1/1/1", "G,H,1,fw,0,0,0,0,zz,1/1/1", "G,H,1,fw,0,0,0,0,1,1/1",
            "K,1", "V,1,0", "T,X", "CAP,BLD,1").forEach {
            assertEquals(GateIn.Other(it), GateCodec.parse(it), "「$it」应当不认")
        }
    }
}
