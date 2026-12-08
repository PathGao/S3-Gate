package io.github.pathgao.s3gate.core.gate

import io.github.pathgao.s3gate.core.gate.proto.BindState
import io.github.pathgao.s3gate.core.gate.proto.ClimbStatus
import io.github.pathgao.s3gate.core.gate.proto.GateCodec
import io.github.pathgao.s3gate.core.gate.proto.MotoNav
import io.github.pathgao.s3gate.core.gate.proto.GateIn
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.gate.proto.SensorKind
import java.io.File
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue
import kotlin.test.fail

/**
 * 共享测试向量 test/vectors/s3ext.txt（设计文档第 7 节）：固件 test/test_s3ext.c 读同一个文件。
 * up = 手机 → 仪表：App 按期望编码，要正好得到文本。down = 仪表 → 手机：App 解析文本，要得到期望。
 * 文件路径由 core/build.gradle.kts 的 systemProperty 给。
 */
class GateVectorsTest {
    private data class Vec(val line: Int, val dir: String, val text: String, val kind: String, val f: Map<String, String>)

    private fun load(): List<Vec> {
        val path = System.getProperty("s3.vectors") ?: fail("没给 s3.vectors（core/build.gradle.kts）")
        return File(path).readLines().mapIndexedNotNull { i, raw ->
            if (raw.isBlank() || raw.startsWith("#")) return@mapIndexedNotNull null
            val p = raw.split('|')
            assertEquals(3, p.size, "第 ${i + 1} 行不是 方向|文本|期望")
            val exp = p[2].split(' ')
            Vec(i + 1, p[0], p[1], exp[0], exp.drop(1).associate { it.substringBefore('=') to it.substringAfter('=') })
        }
    }

    private fun mode(v: Vec) = Mode.of(v.f.getValue("mode").toInt())!!

    private fun int(v: Vec, k: String) = v.f.getValue(k).toInt()
    private fun optInt(v: Vec, k: String) = int(v, k).takeIf { it >= 0 }

    /** App 能编码的 up 类型；返回 null = none/legacy */
    private fun encode(v: Vec): String? = when (v.kind) {
        "hello" -> GateCodec.hello(v.f.getValue("app"))
        "mode" -> GateCodec.mode(mode(v))
        "dial" -> GateCodec.dial(mode(v), v.f.getValue("dial").toInt())
        "pal" -> GateCodec.palette(mode(v), v.f.getValue("dial").toInt(), v.f.getValue("pal").toInt())
        "pal_query" -> GateCodec.PALETTE_QUERY
        "dlist_query" -> io.github.pathgao.s3gate.core.gate.proto.DialListCodec.QUERY
        // 向量里是一片：起点 off 开始的这几个，总数 total（0 = 恢复默认）
        "dlist" -> if (int(v, "total") == 0) io.github.pathgao.s3gate.core.gate.proto.DialListCodec.encode(mode(v), emptyList()).single()
            else {
                val part = io.github.pathgao.s3gate.core.gate.proto.DialListCodec.unhex(v.f.getValue("hex"))
                val items = MutableList(int(v, "total")) { 0 }.also { l -> part.forEachIndexed { i, x -> l[int(v, "off") + i] = x } }
                io.github.pathgao.s3gate.core.gate.proto.DialListCodec.encode(mode(v), items)[int(v, "off") / io.github.pathgao.s3gate.core.gate.proto.DialListCodec.CHUNK]
            }
        "set_query" -> GateCodec.SETTINGS_QUERY
        "set" -> GateCodec.setting(v.f.getValue("key"), v.f.getValue("val"))
        "sub" -> GateCodec.subscribe(int(v, "mask"))
        "reset" -> GateCodec.reset(int(v, "item"))
        "gps" -> GateCodec.gps(optInt(v, "alt_dm"), optInt(v, "sats"), optInt(v, "hdop_x10"), optInt(v, "acc_m"), optInt(v, "asc_m"))
        "grade" -> GateCodec.grade(int(v, "x10"), int(v, "q"))
        "bind_query" -> GateCodec.BIND_QUERY
        "climb" -> GateCodec.climb(ClimbStatus(int(v, "st"), int(v, "pid"), int(v, "n"), int(v, "m"), int(v, "len"), int(v, "avg_x10"),
            int(v, "done"), int(v, "left"), int(v, "asc_left"), int(v, "left_avg_x10"), int(v, "to_start")))
        "profile" -> GateCodec.profile(int(v, "pid"), int(v, "start"), int(v, "step"), v.f.getValue("dm").split('/').map { it.toInt() })
        "climb_clear" -> GateCodec.CLIMB_CLEAR
        "note" -> MotoNav.note(int(v, "id"), MotoNav.NoteApp.entries.first { it.code == int(v, "app") }, int(v, "flags") and 1 != 0)
        "note_clear" -> MotoNav.NOTE_OFF
        "ring" -> when (val r = int(v, "ring")) {
            0 -> MotoNav.RING_OFF
            else -> MotoNav.ring(MotoNav.Ring.entries.first { it.code == r }, v.f["exit"]?.toInt())
        }
        "bind" -> {
            val k = SensorKind.of(v.f.getValue("sb"))!!
            v.f.getValue("mac").ifEmpty { null }?.let { GateCodec.bind(k, it) } ?: GateCodec.unbind(k)
        }
        else -> null
    }

    private fun expect(v: Vec): GateIn = when (v.kind) {
        "hello" -> {
            fun slash(k: String) = v.f.getValue(k).split('/').map { it.toInt() }
            GateIn.Hello(v.f.getValue("proto").toInt(), v.f.getValue("fw"), mode(v), slash("dials"), v.f.getValue("caps").toInt(16), slash("counts"))
        }
        "mode" -> GateIn.ModeIs(mode(v))
        "dial" -> GateIn.DialIs(mode(v), v.f.getValue("dial").toInt())
        "pal" -> GateIn.PaletteIs(mode(v), v.f.getValue("dial").toInt(), v.f.getValue("pal").toInt())
        "pal_end" -> GateIn.PalettesEnd
        "dlist" -> GateIn.DialListPart(mode(v), int(v, "custom") == 1, int(v, "total"), int(v, "off"),
            io.github.pathgao.s3gate.core.gate.proto.DialListCodec.unhex(v.f.getValue("hex")))
        "dlist_end" -> GateIn.DialListsEnd
        "set" -> GateIn.SettingIs(v.f.getValue("key"), v.f.getValue("val"))
        "set_end" -> GateIn.SettingsEnd
        "batt" -> {
            fun opt(k: String) = v.f.getValue(k).toInt().takeIf { it >= 0 }
            GateIn.Battery(opt("pct"), v.f.getValue("chg") == "1", v.f.getValue("usb") == "1", opt("mv"))
        }
        "bind" -> GateIn.Bind(SensorKind.of(v.f.getValue("sb"))!!, v.f.getValue("mac").ifEmpty { null }, BindState.of(int(v, "state"))!!)
        "bind_end" -> GateIn.BindsEnd
        "reset" -> GateIn.ResetDone(int(v, "item"))
        "wheel" -> GateIn.Wheel(int(v, "m"))
        "lr" -> GateIn.Live(
            v.f.getValue("t").toLong(), optInt(v, "kmh_x10"), int(v, "src"), int(v, "dist_m"), int(v, "ride_s"), int(v, "max_x10"),
            optInt(v, "cad"), optInt(v, "hr"), optInt(v, "pwr"), optInt(v, "bal"),
        )
        "lg" -> {
            fun o(k: String) = int(v, k).takeIf { it != -1 }
            GateIn.LiveG(v.f.getValue("t").toLong(), o("lean_x10"), o("lat_x100"), o("lon_x100"))
        }
        "mapstyle" -> if (int(v, "tok") == 0) GateIn.MapStyle(0) else {
            fun hex(k: String) = v.f.getValue(k).toInt(16)
            GateIn.MapStyle(int(v, "tok"), int(v, "x"), int(v, "y"), int(v, "w"), int(v, "h"), int(v, "clip"), int(v, "cx"), int(v, "cy"),
                int(v, "mpx100"), v.f.getValue("col").split('/').map { it.toInt(16) }, hex("off"), hex("route"), hex("edge"), hex("passed"),
                int(v, "rw"), int(v, "ew"), int(v, "pw"), int(v, "flags"))
        }
        "none" -> GateIn.Other(v.text)
        else -> fail("第 ${v.line} 行：不认识的类型 ${v.kind}")
    }

    @Test fun sharedVectors() {
        val all = load()
        var up = 0; var down = 0
        all.forEach { v ->
            when (v.dir) {
                "up" -> encode(v)?.let { assertEquals(v.text, it, "第 ${v.line} 行编码"); up++ }
                "down" -> {
                    val got = GateCodec.parse(v.text)
                    assertEquals(expect(v), got, "第 ${v.line} 行解析"); down++
                    // 视角号（全彩帧 fmt 2 的 tok）：固件 s3ext_mapstyle_gtok 读同一条向量
                    v.f["gtok"]?.let { assertEquals(it.toInt(), io.github.pathgao.s3gate.core.map.FullColor.gtok(got as GateIn.MapStyle), "第 ${v.line} 行视角号") }
                }
                else -> fail("第 ${v.line} 行：方向 ${v.dir}")
            }
        }
        // 防止文件被删空或换了格式后测试空跑
        assertTrue(up >= 20 && down >= 24, "up $up, down $down")
    }
}
