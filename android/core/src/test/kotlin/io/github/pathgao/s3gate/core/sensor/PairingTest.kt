package io.github.pathgao.s3gate.core.sensor

import io.github.pathgao.s3gate.core.gate.proto.SensorKind
import io.github.pathgao.s3gate.core.state.Step
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertTrue

class PairingTest {
    private var p = Pairing()
    private fun on(e: Pairing.Event) { p = (p.on(e) as Step.Ok).next }

    @Test fun scanPairResultBackToScan() {
        assertTrue(p.on(Pairing.Event.StartScan(SensorKind.HR)) is Step.Rejected, "仪表没连上")
        on(Pairing.Event.LinkUp)
        on(Pairing.Event.StartScan(SensorKind.HR))
        on(Pairing.Event.Pair(SensorKind.HR, "aa:bb:cc:dd:ee:ff"))
        assertEquals(Pairing.State.PAIRING to "AA:BB:CC:DD:EE:FF", p.state to p.target)
        assertTrue(p.on(Pairing.Event.Pair(SensorKind.CSC, "01:02:03:04:05:06")) is Step.Rejected, "一次只绑一个")
        assertTrue(p.on(Pairing.Event.PairResult(p.request - 1, true)) is Step.Rejected, "过期结果")
        on(Pairing.Event.PairResult(p.request, true))
        assertEquals(Pairing.State.PAIRED, p.state)
        on(Pairing.Event.Dismiss)
        assertEquals(Pairing.State.SCANNING, p.state, "绑之前在搜索，绑完回到搜索")
    }

    @Test fun linkDownDropsPendingResult() {
        on(Pairing.Event.LinkUp)
        on(Pairing.Event.Pair(SensorKind.PWR, "01:02:03:04:05:06"))
        val req = p.request
        on(Pairing.Event.LinkDown)
        assertEquals(Pairing.State.UNAVAILABLE, p.state)
        assertTrue(p.on(Pairing.Event.PairResult(req, true)) is Step.Rejected)
    }
}
