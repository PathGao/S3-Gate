package io.github.pathgao.s3gate.core.record

import io.github.pathgao.s3gate.core.feed.FeedSnap
import io.github.pathgao.s3gate.core.feed.Fix
import io.github.pathgao.s3gate.core.gate.proto.GateIn
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.state.Step
import java.io.File
import java.nio.file.Files
import kotlin.test.AfterTest
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNull
import kotlin.test.assertTrue

class RecordTest {
    private val root: File = Files.createTempDirectory("rec").toFile()
    @AfterTest fun clean() { root.deleteRecursively() }

    private fun row(i: Int) = TrackRow(i * 1000L, 30.0 + i * 1e-5, 120.0, 12.3 + i, 18.0, 90, 4.0, 18.5, 2, i * 5.0,
        if (i % 2 == 0) 85 else null, 140, 210, 49, -1.5, i / 10, null)

    @Test fun trackRowCsvRoundTrip() {
        val r = row(3)
        assertEquals(r.copy(lat = 30.00003, alt = 15.3), TrackRow.parse(r.csv()))
        val empty = TrackRow(1, null, null, null, null, null, null, null, 0, 0.0, null, null, null, null, null, null, null)
        assertEquals(empty, TrackRow.parse(empty.csv()))
        assertNull(TrackRow.parse("1,2,3"))
    }

    @Test fun modelCsvOnlyWhenModelRows() {
        val store = RecordStore(root)
        val r = store.start("20261207-090000", Mode.BIKE, 1_796_500_000_000L, 0, 0)
        r.track(row(0))
        val m = ModelRow(1000, 18_500, 4, 230, 254, 2, 50, 19, 88, null)
        r.model(m); r.model(m.copy(tMs = 2000, wbalJ = null, shiftDir = 0, pwrEst = 180))
        store.finish(r, 3000)
        assertEquals(listOf(m, m.copy(tMs = 2000, wbalJ = null, shiftDir = 0, pwrEst = 180)), store.model("20261207-090000"))
        assertEquals(ModelRow.HEADER, File(store.dir("20261207-090000"), "model.csv").readLines().first())
        // 没有骑行模型的记录不建 model.csv
        val r2 = store.start("20261207-100000", Mode.MOTO, 1_796_500_000_000L, 0, 0)
        r2.track(row(0)); store.finish(r2, 1000)
        assertTrue(!File(store.dir("20261207-100000"), "model.csv").exists())
        assertTrue(store.model("20261207-100000").isEmpty())
    }

    @Test fun miniJsonRoundTrip() {
        val m = linkedMapOf<String, Any?>("id" to "a\"b\\c\n中文", "n" to 3, "d" to 1.5, "t" to true, "z" to null, "big" to 1_796_500_000_000L)
        val p = MiniJson.parse(MiniJson.write(m))
        assertEquals("a\"b\\c\n中文", p["id"]); assertEquals(3.0, p["n"]); assertEquals(1.5, p["d"]); assertEquals(true, p["t"])
        assertTrue(p.containsKey("z") && p["z"] == null); assertEquals(1_796_500_000_000.0, p["big"])
    }

    @Test fun writeReadRoundTripAndSummary() {
        val store = RecordStore(root)
        val r = store.start("20261207-080000", Mode.BIKE, 1_796_500_000_000L, 10_000, 28800, mapOf("fw" to "0.4.0", "ftp" to 250))
        val rows = (0 until 120).map { row(it).copy(tMs = 10_000 + it * 1000L) }
        rows.forEach { r.track(it); r.flushIfDue(it.tMs) }
        r.g(GRow(10_500, 12.5, 0.31, -0.12))
        r.event(EventRow(10_000, "start")); r.event(EventRow(50_000, "pause", "用户,暂停"))
        val s = store.finish(r, 130_000)
        assertEquals(rows.map { TrackRow.parse(it.csv()) }, store.track("20261207-080000"))
        assertEquals(listOf(EventRow(10_000, "start"), EventRow(50_000, "pause", "用户 暂停")), store.events("20261207-080000"))
        assertEquals(120, s.elapsedS); assertEquals(120, s.timerS); assertEquals(120, s.movingS)
        assertEquals(595.0, s.distM); assertEquals(140, s.avgHr); assertEquals(210, s.maxPwr); assertEquals(85, s.avgCad); assertEquals(11, s.ascM)
        assertEquals(595.0 / 120 * 3.6, s.avgKmh!!, 1e-9)
        val meta = store.meta("20261207-080000")!!
        assertEquals(true, meta["done"]); assertEquals("0.4.0", meta["fw"])
        // 新开一个 store（App 重启）也能列出来
        assertEquals(listOf(s), RecordStore(root).list())
        assertEquals("t_ms,lean_deg,g_lat,g_lon\n10500,12.5,0.31,-0.12\n", File(root, "20261207-080000/g.csv").readText())
    }

    @Test fun recoverUnfinished() {
        val store = RecordStore(root)
        val r = store.start("20261207-090000", Mode.MOTO, 1_796_503_600_000L, 0, 0)
        (0 until 30).forEach { r.track(row(it)) }
        r.flush()   // 被杀：没调 finish
        val again = RecordStore(root)
        assertTrue(again.list().isEmpty())
        val rec = again.recover()
        assertEquals(1, rec.size); assertTrue(rec[0].recovered); assertEquals(29, rec[0].elapsedS)
        assertEquals(rec, again.list())
        assertTrue(again.recover().isEmpty(), "补过的不再补")
    }

    @Test fun mergerPrefersGaugeAndFallsBackToPhone() {
        val m = TrackMerger()
        fun snap(t: Long, d: Double) = FeedSnap(Fix(t, 0, 30.0, 120.0, 10.0, 20.0, 45.0, 3.0, 9), 10.0, 2.0, 2, 4, d)
        fun live(t: Long, dist: Int) = GateIn.Live(t, 251, 2, dist, 10, 300, 88, 150, 200, 50)
        val a = m.row(1000, snap(1000, 0.0), live(1, 1000), 1000)
        assertEquals(25.1 to 2, a.speed to a.src); assertEquals(0.0, a.distM)
        val b = m.row(2000, snap(2000, 6.0), live(2, 1007), 2000)
        assertEquals(7.0, b.distM, "仪表里程的增量")
        // 仪表 3 秒没数据：用 GPS 车速和手机距离
        val c = m.row(6000, snap(6000, 14.0), live(2, 1007), 2000)
        assertEquals(20.0 to 1, c.speed to c.src); assertEquals(15.0, c.distM); assertNull(c.hr)
        // 仪表重启里程归零：这一步用手机距离
        val d = m.row(7000, snap(7000, 20.0), live(3, 0), 7000)
        assertEquals(21.0, d.distM)
    }

    @Test fun phoneRideStates() {
        var r = PhoneRide()
        fun on(e: PhoneRide.Event) { r = (r.on(e) as Step.Ok).next }
        on(PhoneRide.Event.Start); assertEquals(PhoneRide.State.ACQUIRING, r.state)
        on(PhoneRide.Event.Gnss(PhoneRide.Gps.OK)); assertEquals(PhoneRide.State.RECORDING, r.state)
        on(PhoneRide.Event.GateLost); assertTrue(r.gateLost)
        assertTrue(r.on(PhoneRide.Event.GateLost) is Step.Rejected)
        on(PhoneRide.Event.GateBack); on(PhoneRide.Event.Pause); on(PhoneRide.Event.Resume)
        on(PhoneRide.Event.Stop); assertEquals(PhoneRide.State.SAVING, r.state)
        assertTrue(r.on(PhoneRide.Event.Saved(r.saveJob - 1)) is Step.Rejected, "过期的保存结果")
        on(PhoneRide.Event.Saved(r.saveJob)); on(PhoneRide.Event.Done)
        assertEquals(PhoneRide.State.IDLE, r.state); assertEquals(1, r.saveJob)
    }
}
