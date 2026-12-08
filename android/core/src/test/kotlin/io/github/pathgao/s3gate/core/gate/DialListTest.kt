package io.github.pathgao.s3gate.core.gate

import io.github.pathgao.s3gate.core.fake.FakeGate
import io.github.pathgao.s3gate.core.gate.link.GateSession
import io.github.pathgao.s3gate.core.gate.link.Phase
import io.github.pathgao.s3gate.core.gate.link.TransportEvent
import io.github.pathgao.s3gate.core.gate.proto.DialList
import io.github.pathgao.s3gate.core.gate.proto.DialListCodec
import io.github.pathgao.s3gate.core.gate.proto.DialListEdit
import io.github.pathgao.s3gate.core.gate.proto.DialListRx
import io.github.pathgao.s3gate.core.gate.proto.GateCodec
import io.github.pathgao.s3gate.core.gate.proto.GateIn
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.state.Step
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertIs
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** 表盘列表（设计文档 6.3 `#SL` / `G,DL`，能力位 18）：编解码、分片拼接、表盘管理页的编辑状态、和假仪表走一遍 */
class DialListTest {
    @Test fun encodeChunks() {
        assertEquals(listOf("#SL,1,0"), DialListCodec.encode(Mode.BIKE, emptyList()))
        assertEquals(listOf("#SL,2,3,0,0811ff"), DialListCodec.encode(Mode.CAR, listOf(8, 17, 255)))
        val l = (0 until 70).toList()
        val c = DialListCodec.encode(Mode.CAR, l)
        assertEquals(3, c.size)
        assertTrue(c[0].startsWith("#SL,2,70,0,0001") && c[1].startsWith("#SL,2,70,32,20") && c[2].startsWith("#SL,2,70,64,40"))
        assertTrue(c.all { it.length <= 80 }, "一条 ≤ 80 字节")
    }

    @Test fun parseAndAssemble() {
        val p = GateCodec.parse("G,DL,2,1,3,0,0811ff")
        assertEquals(GateIn.DialListPart(Mode.CAR, true, 3, 0, listOf(8, 17, 255)), p)
        assertEquals(GateIn.DialListsEnd, GateCodec.parse("G,DLE"))
        // 不合法的当 Other：长度不对、超出总数、奇数位十六进制、模式越界
        listOf("G,DL,2,1,3,0", "G,DL,2,1,2,1,0102", "G,DL,2,1,3,0,081", "G,DL,3,1,1,0,00", "G,DL,2,2,1,0,00").forEach {
            assertIs<GateIn.Other>(GateCodec.parse(it), it)
        }
        val rx = DialListRx()
        val all = (0 until 70).toList()
        val parts = all.chunked(32).mapIndexed { i, c -> GateIn.DialListPart(Mode.CAR, false, 70, i * 32, c) }
        assertNull(rx.feed(parts[0])); assertNull(rx.feed(parts[1]))
        assertEquals(DialList(false, all), rx.feed(parts[2]))
        // 丢了一片：不拼；下一份从 0 重新开始照拼
        assertNull(rx.feed(parts[0])); assertNull(rx.feed(parts[2]))
        assertEquals(DialList(true, listOf(4)), rx.feed(GateIn.DialListPart(Mode.CAR, true, 1, 0, listOf(4))))
    }

    private val all = listOf(
        DialListEdit.Entry(0, main = true, beta = false), DialListEdit.Entry(1, main = false, beta = false),
        DialListEdit.Entry(2, main = true, beta = false), DialListEdit.Entry(3, main = true, beta = true),
        DialListEdit.Entry(4, main = true, beta = false),
    )

    @Test fun editState() {
        val e = DialListEdit.of(all, DialList(false, listOf(0, 1, 2, 4, 99)))
        assertEquals(listOf(0, 1, 2, 4), e.shown, "仪表报来的不认识的序号丢掉")
        assertEquals(emptyList(), e.hiddenRegular)
        assertEquals(listOf(3), e.hiddenBeta.map { it.index })
        // 勾上 Beta：加到最后；拖动
        val e2 = e.toggle(3).move(4, 0)
        assertEquals(listOf(3, 0, 1, 2, 4), e2.shown)
        // 取消：进「没显示的」；至少留一个主表盘（侧页不算）
        val one = e.toggle(0).toggle(2).toggle(4)
        assertEquals(listOf(1), one.shown.filter { it == 1 })
        assertEquals(listOf(4), one.shown.filter { all[it].main } .let { one.shown.filter { i -> all.first { a -> a.index == i }.main } })
        assertTrue(!one.canHide(4))
        assertEquals(one, one.toggle(4), "最后一个主表盘拿不掉")
        assertTrue(one.canHide(1), "侧页随时能取消")
        assertEquals(listOf(0, 2), one.hiddenRegular.map { it.index }.filter { it != 1 })
        // 越界的拖动不动
        assertEquals(e, e.move(0, 9))
    }

    @Test fun replacementForCurrent() {
        val e = DialListEdit(all, listOf(1, 2, 0))
        assertNull(e.replacementFor(0), "还在列表里：不换")
        assertEquals(2, e.replacementFor(4), "被取消：列表里第一个主表盘（跳过侧页）")
        assertEquals(2, e.replacementFor(3), "没勾的 Beta 也一样")
        assertEquals(2, e.replacementFor(null))
    }

    /** 和假仪表走一遍：握手拉列表 → 改 → 当前表盘被取消时换成第一个并回报 G,D → 恢复默认 */
    @Test fun endToEndWithFakeGate() {
        val notices = mutableListOf<String>()
        val gate = FakeGate(mode = Mode.CAR, defaultLists = listOf((0 until 15).toList(), listOf(2, 3, 4), (0 until 62).filter { it != 26 }))
        lateinit var s: GateSession
        fun pump() { while (true) gate.receive(String(s.queue.next() ?: return)) }
        s = GateSession("0.1.0", { 0L to 480 }, notice = { notices += it })
        gate.onNotify = { s.onNotify(it, 0) }
        s.onTransport(TransportEvent.CONNECTING, 0); s.onTransport(TransportEvent.SUBSCRIBED, 0)
        gate.subscribed(); pump()
        assertEquals(Phase.READY, s.state.phase)
        assertEquals(DialList(false, listOf(2, 3, 4)), s.state.dialLists[Mode.BIKE])
        assertEquals(2, s.state.dials!![1], "假仪表开机：存的 0 不在默认列表里，用第一个")
        assertEquals(61, s.state.dialLists[Mode.CAR]!!.items.size)
        // 汽车：只留 C 两个，当前 0 被取消 → 换成列表第一个 40
        assertIs<Step.Ok<*>>(s.requestDialList(Mode.CAR, listOf(40, 26), 10))
        assertEquals(Mode.CAR to listOf(40, 26), s.state.pendingDialList)
        pump()
        assertEquals(DialList(true, listOf(40, 26)), s.state.dialLists[Mode.CAR])
        assertNull(s.state.pendingDialList)
        assertEquals(40, s.state.dials!![2])
        // 不在列表里的表盘 #SD 不换
        s.requestDial(Mode.CAR, 5, 20); pump()
        assertEquals(40, s.state.dials!![2])
        // 正在等回应时不能再发
        s.requestDialList(Mode.BIKE, listOf(4), 30)
        assertIs<Step.Rejected>(s.requestDialList(Mode.BIKE, listOf(3), 30))
        pump()
        // 恢复默认
        s.requestDialList(Mode.CAR, emptyList(), 40); pump()
        assertEquals(false, s.state.dialLists[Mode.CAR]!!.custom)
        assertTrue(notices.none { "没完全照" in it }, notices.toString())
        // 70 个的列表分三片发，照样拼齐
        val big = (0 until 62).filter { it != 26 }.reversed()
        s.requestDialList(Mode.CAR, big, 50); pump()
        assertEquals(DialList(true, big), s.state.dialLists[Mode.CAR])
        // 断开清掉
        s.onTransport(TransportEvent.DISCONNECTED, 60)
        assertTrue(s.state.dialLists.isEmpty())
    }

    @Test fun oldFirmwareRejected() {
        val gate = FakeGate().apply { dialListCap = false }
        lateinit var s: GateSession
        fun pump() { while (true) gate.receive(String(s.queue.next() ?: return)) }
        s = GateSession("0.1.0", { 0L to 480 })
        gate.onNotify = { s.onNotify(it, 0) }
        s.onTransport(TransportEvent.CONNECTING, 0); s.onTransport(TransportEvent.SUBSCRIBED, 0)
        gate.subscribed(); pump()
        assertTrue("#SL?" !in gate.received)
        assertIs<Step.Rejected>(s.requestDialList(Mode.CAR, listOf(1), 0))
    }

    @Test fun timeout() {
        val s = GateSession("0.1.0", { 0L to 480 })
        s.onTransport(TransportEvent.CONNECTING, 0); s.onTransport(TransportEvent.SUBSCRIBED, 0)
        s.onNotify("U,1", 0); s.onNotify("G,H,1,0.5.0,2,0,0,0,7c0ef,15/9/71", 0)
        assertIs<Step.Ok<*>>(s.requestDialList(Mode.CAR, listOf(1, 2), 10))
        s.tick(2_100)
        assertNull(s.state.pendingDialList)
    }
}
