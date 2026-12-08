package io.github.pathgao.s3gate.core.gate

import io.github.pathgao.s3gate.core.fake.FakeGate
import io.github.pathgao.s3gate.core.gate.link.GateSession
import io.github.pathgao.s3gate.core.gate.link.Phase
import io.github.pathgao.s3gate.core.gate.link.TransportEvent
import io.github.pathgao.s3gate.core.gate.proto.GateIn
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.state.Step
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNull
import kotlin.test.assertTrue

class GateSessionTest {
    private val notices = mutableListOf<String>()
    private var wall = 1_796_500_000_000L
    private val s = GateSession("0.1.0", { wall to 480 }, notice = { notices += it })
    private fun sent() = generateSequence { s.queue.next() }.map { String(it) }.toList()

    private fun toSubscribed(now: Long = 0) {
        s.onTransport(TransportEvent.CONNECTING, now)
        s.onTransport(TransportEvent.SUBSCRIBED, now)
    }

    private fun toReady(mode: Int = 0) {
        toSubscribed()
        s.onNotify("U,1", 10)
        s.onNotify("G,H,1,0.4.0,$mode,3,0,12,c9,30/25/38", 50)
        sent()
    }

    /**
     * 架构 4：重连后完整快照由 G,H 触发（PhoneHub 收到 Hello 就补发）。监听收到 Hello 时会话已经是 READY，
     * 这时 feed 的原命令能发出去；地图订阅断开时清掉，等握手后仪表重报（G,H 之后的 G,MS）
     */
    @Test fun helloListenerSeesReadyForSnapshot() {
        var phaseAtHello: Phase? = null
        var sentAtHello = emptyList<String>()
        lateinit var ss: GateSession
        ss = GateSession("0.1.0", { wall to 480 }, listener = { m, _ ->
            if (m is io.github.pathgao.s3gate.core.gate.proto.GateIn.Hello) {
                phaseAtHello = ss.state.phase
                ss.feed("R,120")   // 快照里的方向距离
                sentAtHello = generateSequence { ss.queue.next() }.map { String(it) }.toList()
            }
        })
        ss.onTransport(TransportEvent.CONNECTING, 0)
        ss.onTransport(TransportEvent.SUBSCRIBED, 0)
        ss.onNotify("G,MS,25099,0,0,466,466,222,233,256,125,c8ecff,1a4578,88cc66,66bbee,c8ecff,ff3399,000000,90ccff,8,0,4,1", 5)
        ss.onNotify("U,1", 10)
        ss.onNotify("G,H,1,0.4.0,0,3,0,12,c9,30/25/38", 50)
        assertEquals(Phase.READY, phaseAtHello)
        assertTrue("R,120" in sentAtHello, sentAtHello.toString())
        ss.onTransport(TransportEvent.DISCONNECTED, 100)
        assertEquals(null, ss.state.mapStyle)
    }

    @Test fun idleToConnectingToSubscribed() {
        assertEquals(Phase.IDLE, s.state.phase)
        s.onTransport(TransportEvent.CONNECTING, 0)
        assertEquals(Phase.CONNECTING, s.state.phase)
        s.onTransport(TransportEvent.SUBSCRIBED, 0)
        assertEquals(Phase.SUBSCRIBED, s.state.phase)
        assertTrue(sent().isEmpty(), "订阅完成前后都不主动发，等 U,1")
    }

    @Test fun verifiedSendsClockThenHello() {
        toSubscribed()
        s.onNotify("U,1", 10)
        assertEquals(Phase.HELLO, s.state.phase)
        assertEquals(listOf("#TM,1796500000,480", "#SH,1,0.1.0"), sent())
        assertEquals(wall, s.state.clockSentUtcMs)
    }

    @Test fun repeatedVerifiedIgnored() {
        toSubscribed()
        s.onNotify("U,1", 10); sent()
        s.onNotify("U,1", 300); s.onNotify("U,1", 1500)
        assertTrue(sent().isEmpty())
        assertEquals(Phase.HELLO, s.state.phase)
    }

    @Test fun verifiedBeforeSubscribeCallback() {
        s.onTransport(TransportEvent.CONNECTING, 0)
        s.onNotify("U,1", 5)
        assertEquals(Phase.HELLO, s.state.phase)
        s.onTransport(TransportEvent.SUBSCRIBED, 6)
        assertEquals(Phase.HELLO, s.state.phase, "晚到的订阅回调不把阶段倒回去")
    }

    @Test fun noVerifiedWithin2sStillSaysHello() {
        toSubscribed(0)
        s.tick(1_999); assertEquals(Phase.SUBSCRIBED, s.state.phase)
        s.tick(2_000); assertEquals(Phase.HELLO, s.state.phase)
        assertEquals(listOf("#TM,1796500000,480", "#SH,1,0.1.0"), sent())
    }

    @Test fun helloReplyMakesReady() {
        toSubscribed()
        s.onNotify("U,1", 10)
        s.onNotify("G,H,1,0.4.0,1,3,0,12,c9,30/25/38", 200)
        assertEquals(Phase.READY, s.state.phase)
        assertEquals(Mode.BIKE, s.state.mode)
        assertEquals(listOf(3, 0, 12), s.state.dials)
        assertEquals("0.4.0", s.state.hello?.firmware)
    }

    @Test fun no_GH_within_2s_isLegacy() {
        toSubscribed()
        s.onNotify("U,1", 0)
        s.tick(1_999); assertEquals(Phase.HELLO, s.state.phase)
        s.tick(2_000); assertEquals(Phase.LEGACY, s.state.phase)
        assertTrue(notices.single().contains("升级固件"))
        assertTrue(s.state.connected)
    }

    @Test fun legacyForgetsPreviousGateInfo() {
        toReady(mode = 2)
        s.onTransport(TransportEvent.DISCONNECTED, 100)
        assertEquals(Mode.CAR, s.state.mode, "断开后留着最近一次的模式")
        toSubscribed(200); s.onNotify("U,1", 200); s.tick(2_200)
        assertEquals(Phase.LEGACY, s.state.phase)
        assertNull(s.state.mode)
        assertNull(s.state.hello)
        assertNull(s.state.dials)
    }

    @Test fun lateHelloLiftsLegacy() {
        toSubscribed(); s.onNotify("U,1", 0); s.tick(2_000)
        s.onNotify("G,H,1,0.4.0,2,3,0,12,c9,30/25/38", 2_500)
        assertEquals(Phase.READY, s.state.phase)
        assertEquals(Mode.CAR, s.state.mode)
    }

    @Test fun helloOutsideHandshakeIgnored() {
        s.onNotify("G,H,1,0.4.0,2,3,0,12,c9,30/25/38", 0)
        assertEquals(Phase.IDLE, s.state.phase)
        assertNull(s.state.mode)
    }

    @Test fun disconnectClearsQueueBatteryAndPending() {
        toReady()
        s.onNotify("V,50,0,0,3800", 60)
        s.requestMode(Mode.CAR, 100)
        s.onTransport(TransportEvent.DISCONNECTED, 200)
        assertEquals(Phase.IDLE, s.state.phase)
        assertTrue(s.queue.isEmpty)
        assertNull(s.state.battery)
        assertNull(s.state.pendingMode)
        assertEquals("0.4.0", s.state.hello?.firmware, "断开后保留最近一次的仪表信息")
        assertTrue(notices.last().contains("没切成"))
    }

    @Test fun battery() {
        toReady()
        s.onNotify("V,-1,0,1,-1", 60)
        assertEquals(GateIn.Battery(null, false, true, null), s.state.battery)
    }

    @Test fun modeSwitchWaitsForReport() {
        toReady(mode = 0)
        assertTrue(s.requestMode(Mode.BIKE, 100) is Step.Ok)
        assertEquals(listOf("#SM,1"), sent())
        assertEquals(Mode.MOTO, s.state.mode, "没回报前高亮不变")
        assertEquals(Mode.BIKE, s.state.pendingMode)
        s.onNotify("G,M,1", 300)
        assertEquals(Mode.BIKE, s.state.mode)
        assertNull(s.state.pendingMode)
    }

    @Test fun modeSwitchTimesOut() {
        toReady(mode = 0)
        s.requestMode(Mode.CAR, 100)
        s.tick(2_099); assertEquals(Mode.CAR, s.state.pendingMode)
        s.tick(2_100)
        assertNull(s.state.pendingMode)
        assertEquals(Mode.MOTO, s.state.mode)
        assertTrue(notices.last().contains("没有回应"))
    }

    @Test fun modeSwitchRejections() {
        assertEquals("仪表没连上", (s.requestMode(Mode.BIKE, 0) as Step.Rejected).why)
        toSubscribed(); s.onNotify("U,1", 0); s.tick(2_000)
        assertTrue((s.requestMode(Mode.BIKE, 2_100) as Step.Rejected).why.contains("太旧"))
        s.onTransport(TransportEvent.DISCONNECTED, 2_200)
        toReady(mode = 1)
        assertEquals("已经是自行车模式", (s.requestMode(Mode.BIKE, 3_000) as Step.Rejected).why)
        s.requestMode(Mode.CAR, 3_000)
        assertEquals("正在等仪表回应", (s.requestMode(Mode.MOTO, 3_100) as Step.Rejected).why)
    }

    @Test fun deviceSideSwitchFollows() {
        toReady(mode = 0)
        s.onNotify("G,M,2", 500)
        assertEquals(Mode.CAR, s.state.mode)
        assertTrue(notices.isEmpty())
    }

    @Test fun deviceSwitchWinsOverPending() {
        toReady(mode = 0)
        s.requestMode(Mode.BIKE, 100)
        s.onNotify("G,M,2", 200)
        assertEquals(Mode.CAR, s.state.mode)
        assertNull(s.state.pendingMode)
        assertTrue(notices.last().contains("汽车"))
    }

    @Test fun dialReport() {
        toReady()
        s.onNotify("G,D,2,5", 100)
        assertEquals(listOf(3, 0, 5), s.state.dials)
    }

    @Test fun readyAsksSettingsAndPalettesByCaps() {
        toSubscribed(); s.onNotify("U,1", 10); sent()
        s.onNotify("G,H,1,0.4.0,0,3,0,12,cb,15/8/62", 50)
        assertEquals(listOf("#SK?", "#SP?"), sent())
        // 没有设置、配色能力位的固件不问
        s.onTransport(TransportEvent.DISCONNECTED, 60); toSubscribed(70); s.onNotify("U,1", 80); sent()
        s.onNotify("G,H,1,0.4.0,0,3,0,12,c8,15/8/62", 90)
        assertTrue(sent().isEmpty())
    }

    @Test fun dialRequestWaitsForReport() {
        toReady()
        assertTrue(s.requestDial(Mode.BIKE, 4, 100) is Step.Ok)
        assertEquals(listOf("#SD,1,4"), sent())
        assertEquals(Mode.BIKE to 4, s.state.pendingDial)
        assertEquals(0, s.state.dials!![1], "没回报前不挪高亮")
        assertTrue(s.requestDial(Mode.BIKE, 5, 150) is Step.Rejected)
        s.onNotify("G,D,1,4", 200)
        assertEquals(4, s.state.dials!![1]); assertNull(s.state.pendingDial)
        assertTrue(s.requestDial(Mode.BIKE, 4, 300) is Step.Rejected, "已经是这个表盘")
    }

    @Test fun dialRejectedByGateKeepsOld() {
        toReady()
        s.requestDial(Mode.MOTO, 1, 100); sent()
        s.onNotify("G,D,0,3", 150)   // 侧页不能选，仪表回报原值
        assertEquals(3, s.state.dials!![0]); assertNull(s.state.pendingDial)
        assertEquals("仪表没换成这个表盘", notices.last())
    }

    @Test fun dialTimeout() {
        toReady()
        s.requestDial(Mode.CAR, 7, 100)
        s.tick(2_099); assertTrue(s.state.pendingDial != null)
        s.tick(2_100); assertNull(s.state.pendingDial)
        assertEquals("仪表没有回应，表盘没换", notices.last())
    }

    @Test fun paletteFlow() {
        toSubscribed(); s.onNotify("U,1", 10); s.onNotify("G,H,1,0.4.0,0,3,0,12,cb,15/8/62", 50); sent()
        s.onNotify("G,P,2,0,0", 60); s.onNotify("G,P,0,10,3", 61); s.onNotify("G,PE", 62)
        assertEquals(3, s.state.palettes[Mode.MOTO to 10])
        assertTrue(s.requestPalette(Mode.MOTO, 10, 3, 100) is Step.Rejected, "已经是这套")
        assertTrue(s.requestPalette(Mode.MOTO, 10, 4, 100) is Step.Ok)
        assertEquals(listOf("#SP,0,10,4"), sent())
        s.onNotify("G,P,0,10,4", 200)
        assertEquals(4, s.state.palettes[Mode.MOTO to 10]); assertNull(s.state.pendingPalette)
        s.requestPalette(Mode.CAR, 0, 1, 300); sent()
        s.tick(2_300); assertNull(s.state.pendingPalette); assertEquals("仪表没有回应，配色没换", notices.last())
    }

    @Test fun paletteNeedsCap() {
        toReady()   // c9：没有配色位
        assertEquals(Step.Rejected("仪表固件不支持换配色"), s.requestPalette(Mode.CAR, 0, 1, 100))
    }

    @Test fun settingFlow() {
        toReady()
        s.onNotify("G,K,br,80", 60); s.onNotify("G,KE", 61)
        assertTrue(s.state.settingsLoaded)
        assertTrue(s.setSetting("br", "80", 100) is Step.Ok); assertTrue(sent().isEmpty(), "和仪表一样就不发")
        assertTrue(s.setSetting("br", "200", 100) is Step.Rejected, "超出范围先挡住")
        assertTrue(s.setSetting("nope", "1", 100) is Step.Rejected)
        assertTrue(s.setSetting("br", "40", 100) is Step.Ok)
        assertEquals(listOf("#SK,br,40"), sent())
        assertEquals("80", s.state.settings["br"], "显示以 G,K 为准")
        assertTrue(s.setSetting("br", "50", 120) is Step.Rejected, "同一个键等回应时不再发")
        assertTrue(s.setSetting("vol", "10", 120) is Step.Ok, "别的键照发")
        s.onNotify("G,K,br,40", 200)
        assertEquals("40", s.state.settings["br"]); assertTrue("br" !in s.state.pendingSettings)
        s.onNotify("G,K,vol,60", 210)   // 仪表没接受
        assertTrue(notices.last().startsWith("仪表没接受这个值"))
        s.setSetting("slp", "300", 300); sent()
        s.tick(2_300); assertTrue(s.state.pendingSettings.isEmpty()); assertEquals("仪表没有回应，设置没改", notices.last())
    }

    @Test fun disconnectClearsSettingsAndPalettes() {
        toReady()
        s.onNotify("G,K,br,80", 60); s.onNotify("G,P,1,0,1", 61)
        s.setSetting("br", "40", 100)
        s.onTransport(TransportEvent.DISCONNECTED, 200)
        assertTrue(s.state.settings.isEmpty() && s.state.palettes.isEmpty() && s.state.pendingSettings.isEmpty())
        assertTrue(!s.state.settingsLoaded)
        assertEquals("和仪表的连接断了，改动没发成", notices.last())
    }

    @Test fun legacyCannotChange() {
        toSubscribed(); s.onNotify("U,1", 10); s.tick(2_010)
        assertTrue(s.requestDial(Mode.CAR, 1, 2_100) is Step.Rejected)
        assertTrue(s.setSetting("br", "40", 2_100) is Step.Rejected)
    }

    @Test fun hourlyClockAndTimeZoneChange() {
        toReady()  // 对时在 now=10
        s.tick(3_600_009); assertTrue(sent().isEmpty())
        wall += 3_600_000
        s.tick(3_600_010); assertEquals(listOf("#TM,1796503600,480"), sent())
        s.onTimeZoneChanged(3_700_000); assertEquals(1, sent().size)
    }

    /** 和假仪表连起来走一遍：订阅 → U,1 → #TM #SH → G,H → 切模式 → G,M → 仪表上切 */
    @Test fun endToEndWithFakeGate() {
        val gate = FakeGate(mode = Mode.MOTO)
        lateinit var session: GateSession
        fun pump() { while (true) gate.receive(String(session.queue.next() ?: return)) }
        session = GateSession("0.1.0", { wall to 480 }, notice = { notices += it })
        gate.onNotify = { session.onNotify(it, 0) }
        session.onTransport(TransportEvent.CONNECTING, 0)
        session.onTransport(TransportEvent.SUBSCRIBED, 0)
        gate.subscribed(); pump()
        assertEquals(Phase.READY, session.state.phase)
        assertEquals(1_796_500_000L to 480, gate.clock)
        assertEquals(76, session.state.battery?.percent)
        session.requestMode(Mode.CAR, 10); pump()
        assertEquals(Mode.CAR, session.state.mode)
        assertEquals(Mode.CAR, gate.mode)
        // 仪表菜单里点中间大图提交：先 G,M 再 G,D
        gate.commitFromMenu(Mode.BIKE, 2)
        assertEquals(Mode.BIKE, session.state.mode)
        assertEquals(2, session.state.dials!![1])
        assertEquals(listOf("#TM,1796500000,480", "#SH,1,0.1.0", "#SK?", "#SP?", "#SB?", "#SL?", "#SM,2"), gate.received)
        // B2：握手后拉到了全部设置和配色
        assertTrue(session.state.settingsLoaded)
        assertEquals("80", session.state.settings["br"])
        assertEquals(0, session.state.palettes[Mode.BIKE to 0])
        // 选表盘、配色、改设置，都以仪表回报为准
        session.requestDial(Mode.CAR, 1, 20); pump()
        assertEquals(1, session.state.dials!![2]); assertNull(session.state.pendingDial)
        session.requestPalette(Mode.BIKE, 0, 1, 30); pump()
        assertEquals(1, session.state.palettes[Mode.BIKE to 0]); assertEquals(1, gate.palettes[1 to 0])
        session.setSetting("br", "35", 40); pump()
        assertEquals("35", session.state.settings["br"]); assertEquals("35", gate.settings["br"])
        session.setSetting("dt", "34/50:11/12/13/15/17/19/21/24/27/30/34", 50); pump()
        assertEquals("34/50:11/12/13/15/17/19/21/24/27/30/34", session.state.settings["dt"])
        // 仪表上点按换配色：App 跟着变
        gate.tapPalette(1, 0)
        assertEquals(0, session.state.palettes[Mode.BIKE to 0])
        assertTrue(notices.isEmpty(), notices.toString())
    }

    @Test fun endToEndWithLegacyFakeGate() {
        val gate = FakeGate(legacy = true)
        val session = GateSession("0.1.0", { wall to 480 })
        gate.onNotify = { session.onNotify(it, 0) }
        session.onTransport(TransportEvent.CONNECTING, 0); session.onTransport(TransportEvent.SUBSCRIBED, 0)
        gate.subscribed()
        generateSequence { session.queue.next() }.forEach { gate.receive(String(it)) }
        session.tick(2_000)
        assertEquals(Phase.LEGACY, session.state.phase)
        assertEquals(1_796_500_000L to 480, gate.clock, "老固件也要对上时")
    }

    /** B3：传感器绑定以 G,B 为准；订阅断开后重发；G,LR 交给监听；#SG #CG 只在 READY 发，#v #p LEGACY 也发 */
    @Test fun b3BindSubscribeLiveWithFakeGate() {
        val gate = FakeGate()
        val heard = mutableListOf<GateIn>()
        val session = GateSession("0.1.0", { wall to 480 }, notice = { notices += it }, listener = { m, _ -> heard += m })
        gate.onNotify = { session.onNotify(it, 0) }
        fun pump() { generateSequence { session.queue.next() }.forEach { gate.receive(String(it)) } }
        session.setSubscription(1)
        session.onTransport(TransportEvent.CONNECTING, 0); session.onTransport(TransportEvent.SUBSCRIBED, 0)
        gate.subscribed(); pump()
        assertEquals(Phase.READY, session.state.phase)
        assertEquals(1, gate.subMask, "连上后补发订阅")
        assertEquals(io.github.pathgao.s3gate.core.gate.proto.BindState.NONE, session.state.sensors[io.github.pathgao.s3gate.core.gate.proto.SensorKind.HR]?.state)
        // 绑心率带：附近有这个 MAC，仪表回「已连」
        gate.sensorsNearby += "AA:BB:CC:DD:EE:01"
        assertTrue(session.requestBind(io.github.pathgao.s3gate.core.gate.proto.SensorKind.HR, "aa:bb:cc:dd:ee:01", "HRM Pro", 10) is Step.Ok)
        assertEquals("AA:BB:CC:DD:EE:01", session.state.pendingBind[io.github.pathgao.s3gate.core.gate.proto.SensorKind.HR])
        pump()
        val hrLink = session.state.sensors[io.github.pathgao.s3gate.core.gate.proto.SensorKind.HR]!!
        assertEquals("AA:BB:CC:DD:EE:01" to io.github.pathgao.s3gate.core.gate.proto.BindState.CONNECTED, hrLink.mac to hrLink.state)
        assertTrue(session.state.pendingBind.isEmpty())
        assertEquals("#SB,hr,AA:BB:CC:DD:EE:01,HRM_Pro", gate.received.last())
        // 传感器走远 → 丢失
        gate.sensorPresence("AA:BB:CC:DD:EE:01", false)
        assertEquals(io.github.pathgao.s3gate.core.gate.proto.BindState.LOST, session.state.sensors[io.github.pathgao.s3gate.core.gate.proto.SensorKind.HR]!!.state)
        // 实时数据
        gate.ride.apply { kmh = 25.0; src = 2; hr = 140 }
        gate.tick(1000)
        val live = session.state.live!!
        assertEquals(250 to 140, live.kmhX10 to live.hr)
        assertTrue(heard.any { it is GateIn.Live })
        // 清零
        assertTrue(session.resetTrip()); pump()
        assertTrue(heard.any { it is GateIn.ResetDone })
        assertEquals(0, gate.ride.distM.toInt())
        // 推送
        session.feed("#SG,1234,9,-1,5,0"); session.feed("#CG,35,2"); session.feed("#v,25"); pump()
        assertEquals("#SG,1234,9,-1,5,0", gate.lastGps); assertEquals("#CG,35,2", gate.lastGrade)
        // 断开：订阅清掉，重连补发
        session.onTransport(TransportEvent.DISCONNECTED, 100); gate.disconnected()
        assertTrue(session.state.sensors.isEmpty()); assertNull(session.state.live)
        session.feed("#v,30")
        assertTrue(generateSequence { session.queue.next() }.none(), "没连上不排队")
        session.onTransport(TransportEvent.CONNECTING, 200); session.onTransport(TransportEvent.SUBSCRIBED, 200)
        gate.subscribed(); pump()
        assertEquals(1, gate.subMask)
        assertTrue(notices.isEmpty(), notices.toString())
    }

    @Test fun bindRejectsBadMacAndTimesOut() {
        toSubscribed()
        s.onNotify("U,1", 10)
        s.onNotify("G,H,1,0.4.0,1,3,0,12,cf,30/25/38", 50)
        assertEquals(listOf("#TM,1796500000,480", "#SH,1,0.1.0", "#SK?", "#SP?", "#SB?"), sent())
        assertTrue(s.requestBind(io.github.pathgao.s3gate.core.gate.proto.SensorKind.CSC, "zz", null, 0) is Step.Rejected)
        assertTrue(s.requestBind(io.github.pathgao.s3gate.core.gate.proto.SensorKind.CSC, "01:02:03:04:05:06", null, 0) is Step.Ok)
        assertEquals(listOf("#SB,csc,01:02:03:04:05:06"), sent())
        s.tick(5_000)
        assertTrue(s.state.pendingBind.isEmpty())
        assertTrue(notices.isNotEmpty())
    }
}
