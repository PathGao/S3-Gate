package io.github.pathgao.s3gate.core.gate

import io.github.pathgao.s3gate.core.gate.proto.GateSettings
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

class GateSettingsTest {
    @Test fun tableCoversDesign65() {
        // 设计文档 6.5 的全部键，顺序无所谓
        val design = setOf("br", "brn", "vol", "slp", "un", "nig", "whl", "hrm", "ftp", "cp", "wp", "fit", "kg", "bkg", "cda", "crr", "base", "dt",
            "tank", "l100", "fuel", "gr", "al_cool", "al_volt", "al_rpm", "sh_up", "sh_dn", "ctmp")
        assertEquals(design, GateSettings.ALL.map { it.key }.toSet())
        assertTrue(GateSettings.ALL.all { it.key.length <= 7 }, "固件 #SK 的键最多 7 个字符")
    }

    @Test fun rangesMatchFirmware() {
        val br = GateSettings.of("br")!!
        assertFalse(br.valid("0")); assertTrue(br.valid("5")); assertTrue(br.valid("100")); assertFalse(br.valid("101"))
        val ftp = GateSettings.of("ftp")!!
        assertTrue(ftp.valid("0"), "0 = 没填"); assertFalse(ftp.valid("49")); assertTrue(ftp.valid("250"))
        assertFalse(GateSettings.of("whl")!!.valid("0"))
        val tank = GateSettings.of("tank")!!
        assertTrue(tank.valid("0"), "0 = 没填"); assertFalse(tank.valid("19")); assertTrue(tank.valid("150")); assertFalse(tank.valid("151"))
        val l100 = GateSettings.of("l100")!!
        assertTrue(l100.valid("0")); assertFalse(l100.valid("29")); assertTrue(l100.valid("300")); assertFalse(l100.valid("301"))
        assertEquals("85", l100.fromInput("8.5")); assertEquals("8.5 L/100km", l100.show("85")); assertNull(l100.fromInput("31"))
    }

    @Test fun nightBrightnessSlider() {
        // 固件 brn：0 或 5–100，默认 30（main/s3ext.c KEYS）
        val brn = GateSettings.of("brn")!!
        assertTrue(brn.valid("0")); assertFalse(brn.valid("4")); assertTrue(brn.valid("5")); assertTrue(brn.valid("100")); assertFalse(brn.valid("101"))
        assertEquals(0, brn.sliderMin); assertEquals(5, GateSettings.of("br")!!.sliderMin)
        assertEquals("0", brn.fromSlider(0f)); assertEquals("0", brn.fromSlider(2.9f)); assertEquals("5", brn.fromSlider(3.2f))
        assertEquals("5", brn.fromSlider(4.9f)); assertEquals("30", brn.fromSlider(30.4f))
        assertTrue(listOf(0f, 1f, 2f, 3f, 4f, 50f, 100f).all { brn.valid(brn.fromSlider(it)) })
        assertEquals("80", GateSettings.of("br")!!.fromSlider(80.7f))
    }

    @Test fun scaledInputAndDisplay() {
        val kg = GateSettings.of("kg")!!
        assertEquals("725", kg.fromInput("72.5")); assertEquals("72.5 kg", kg.show("725")); assertEquals("72.5", kg.toInput("725"))
        assertNull(kg.fromInput("10"))
        val crr = GateSettings.of("crr")!!
        assertEquals("50", crr.fromInput("0.005")); assertEquals("0.005", crr.show("50"))
        assertEquals("--", kg.show(null))
        assertEquals("关", GateSettings.of("al_rpm")!!.show("0"))
        assertEquals("没填", GateSettings.of("ftp")!!.show("0"))
        val brn = GateSettings.of("brn")!!
        assertEquals("不自动降", brn.show("0")); assertEquals("30%", brn.show("30"))
        assertEquals("2 分钟", GateSettings.of("slp")!!.show("120"))
        assertEquals("45 秒", GateSettings.of("slp")!!.show("45"))
    }

    @Test fun gearing() {
        assertTrue(GateSettings.validGearing("34/50:34/30/27/24/21/19/17/15/13/12/11"))
        assertTrue(GateSettings.validGearing(""))
        assertFalse(GateSettings.validGearing("34/50"))
        assertFalse(GateSettings.validGearing("30/34/39/50:11"))
        assertFalse(GateSettings.validGearing("34/:11"))
        assertFalse(GateSettings.validGearing("34/50:11/12/13/14/15/16/17/18/19/21/23/25/28/32"))
        assertTrue(GateSettings.validRatios("3500/2100/1400")); assertFalse(GateSettings.validRatios("1/2/3/4/5/6/7/8/9"))
    }
}
