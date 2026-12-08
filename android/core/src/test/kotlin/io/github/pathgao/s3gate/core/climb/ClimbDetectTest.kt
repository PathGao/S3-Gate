package io.github.pathgao.s3gate.core.climb

import io.github.pathgao.s3gate.core.feed.Fix
import io.github.pathgao.s3gate.core.feed.PhoneFeed
import io.github.pathgao.s3gate.core.gate.proto.Mode
import kotlin.random.Random
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertNotNull
import kotlin.test.assertTrue

/**
 * 爬坡一期识别（docs/free-climb.md 4.4、4.7、4.9；设计文档 §8 B4 验收 1）：合成剖面逐格测。
 * 5 m/s、1 Hz；高程按距离给，气压海拔加 ±0.15 m 噪声（同 B3 模拟器回放）。
 */
class ClimbDetectTest {
    private data class Run(val changes: List<Pair<Double, ClimbDetector.Change>>, val msgs: List<Pair<Double, String>>, val feed: ClimbFeed)

    /** 骑 [s] 秒；[h] 距离 → 高程；[pos] 距离 → 经纬度（默认直线往北）；[kmh] 秒 → 车速 */
    private fun ride(s: Int, noise: Double = 0.15, baro: Boolean = true, kmh: (Int) -> Double = { 18.0 },
                     pos: (Double) -> Pair<Double, Double> = { d -> 30.0 + d / 111_000.0 to 120.0 }, h: (Double) -> Double): Run {
        val rnd = Random(7)
        val feed = ClimbFeed()
        val ch = mutableListOf<Pair<Double, ClimbDetector.Change>>()
        val msgs = mutableListOf<Pair<Double, String>>()
        var d = 0.0
        val det = feed.detector
        for (i in 0 until s) {
            val k = kmh(i)
            d += k / 3.6
            val before = det.phase
            val (lat, lon) = pos(d)
            val out = feed.onSample(i * 1000L, d, h(d) + (rnd.nextDouble() * 2 - 1) * noise, k, baro, lat, lon, bike = true)
            if (det.phase != before) ch += d to when (det.phase) {
                ClimbPhase.CANDIDATE -> ClimbDetector.Change.CANDIDATE
                ClimbPhase.CLIMBING -> ClimbDetector.Change.STARTED
                ClimbPhase.SUMMIT -> ClimbDetector.Change.SUMMIT
                ClimbPhase.IDLE -> if (out.any { it == "#CC" } && before == ClimbPhase.CLIMBING) ClimbDetector.Change.CLEARED
                    else if (before == ClimbPhase.SUMMIT) ClimbDetector.Change.ENDED else ClimbDetector.Change.DROPPED
            }
            out.forEach { msgs += d to it }
        }
        return Run(ch, msgs, feed)
    }

    /** 平路 [flat] 米后上 [len] 米的 [pct] % 坡，再平路 */
    private fun hill(flat: Double, len: Double, pct: Double): (Double) -> Double = { d ->
        50.0 + (d - flat).coerceIn(0.0, len) * pct / 100
    }

    private fun kinds(r: Run) = r.changes.map { it.second }

    @Test fun shortClimbBelowThresholdNotReported() {
        // 6 % × 400 m：分数 2400 < 3500
        val r = ride(300, h = hill(300.0, 400.0, 6.0))
        assertTrue(ClimbDetector.Change.STARTED !in kinds(r), "${r.changes}")
        assertTrue(r.msgs.none { it.second.startsWith("#CS") || it.second.startsWith("#CP") })
    }

    @Test fun lowerThresholdReportsSameClimb() {
        val rnd = ClimbFeed(ClimbDetector(1500))
        var d = 0.0
        val h = hill(300.0, 400.0, 6.0)
        var started = false
        for (i in 0 until 300) { d += 5; rnd.onSample(i * 1000L, d, h(d), 18.0, true, null, null, true); if (rnd.detector.phase == ClimbPhase.CLIMBING) started = true }
        assertTrue(started)
    }

    @Test fun climbConfirmedAtScoreThenSummitAtTop() {
        // 平路 500 m，6 % × 1000 m，平路：起点约 500 m，确认在 500 + 3500/6 ≈ 1083 m 左右，坡顶 1500 m
        val r = ride(600, h = hill(500.0, 1000.0, 6.0))
        assertEquals(listOf(ClimbDetector.Change.CANDIDATE, ClimbDetector.Change.STARTED, ClimbDetector.Change.SUMMIT, ClimbDetector.Change.ENDED), kinds(r), "${r.changes}")
        val start = r.changes[1].first
        assertTrue(start in 1060.0..1140.0, "确认在 $start m")
        // 登顶：过最高点 300 m 没新高；坡终点 = 最高点
        val summit = r.changes[2].first
        assertTrue(summit in 1790.0..1830.0, "登顶在 $summit m")
        val cs3 = r.msgs.filter { it.second.startsWith("#CS,3,") }
        assertTrue(cs3.size in 10..11, "登顶 #CS,3 发 ${cs3.size} 条")
        val f = cs3.first().second.split(',')
        assertEquals(1, f[3].toInt())                 // 第 1 段
        assertEquals(-1, f[4].toInt())                // 共 M 不知道
        assertTrue(f[5].toInt() in 980..1040, "坡长 ${f[5]}")   // 坡长 = 已爬到坡顶
        assertTrue(f[6].toInt() in 58..62, "均坡 ${f[6]}")
        assertEquals(listOf("-1", "-1", "-1", "0"), f.subList(8, 12))
        // 10 秒后 #CC
        val cc = r.msgs.indexOfFirst { it.second == "#CC" }
        assertTrue(cc > r.msgs.indexOf(cs3.last()))
        assertEquals(r.msgs.size - 1, cc, "#CC 之后不再发爬坡消息")
    }

    @Test fun descentEndsClimbEarly() {
        // 6 % × 800 m（升 48 m）后直接 5 % 下坡：降够 max(10, 48×20%) = 10 m 就登顶，坡长仍是到最高点
        val h: (Double) -> Double = { d -> if (d < 1000) 50.0 + (d - 200).coerceAtLeast(0.0) * 0.06 else 98.0 - (d - 1000) * 0.05 }
        val r = ride(400, h = h)
        val summit = r.changes.first { it.second == ClimbDetector.Change.SUMMIT }.first
        assertTrue(summit in 1190.0..1230.0, "登顶在 $summit m")
        val f = r.msgs.first { it.second.startsWith("#CS,3,") }.second.split(',')
        assertTrue(f[5].toInt() in 780..840, "坡长 ${f[5]}")
    }

    @Test fun shortDipStaysOneClimb() {
        // 6 % × 600 m，-3 % × 100 m（降 3 m < 10 m），6 % × 600 m：一段坡
        val h: (Double) -> Double = { d ->
            val x = d - 300
            50.0 + when {
                x < 0 -> 0.0
                x < 600 -> x * 0.06
                x < 700 -> 36 - (x - 600) * 0.03
                x < 1300 -> 33 + (x - 700) * 0.06
                else -> 69.0
            }
        }
        val r = ride(700, h = h)
        assertEquals(1, kinds(r).count { it == ClimbDetector.Change.STARTED }, "${r.changes}")
        assertEquals(1, kinds(r).count { it == ClimbDetector.Change.SUMMIT })
        val f = r.msgs.first { it.second.startsWith("#CS,3,") }.second.split(',')
        assertTrue(f[5].toInt() in 1270..1340, "坡长 ${f[5]}")
    }

    @Test fun twoClimbsNumbered() {
        val h: (Double) -> Double = { d -> hill(200.0, 1000.0, 6.0)(d) - 60 * ((d - 1600).coerceIn(0.0, 1000.0) / 1000) + hill(3000.0, 1000.0, 6.0)(d) - 50 }
        val r = ride(1000, h = h)
        val idx = r.msgs.filter { it.second.startsWith("#CS,3,") }.map { it.second.split(',')[3].toInt() }.distinct()
        assertEquals(listOf(1, 2), idx)
    }

    @Test fun flatNoiseNoClimb() {
        val r = ride(900, noise = 0.3) { 50.0 }
        assertTrue(r.changes.none { it.second == ClimbDetector.Change.STARTED })
        val g = ride(900, noise = 0.0, baro = false) { d -> 50.0 + 1.5 * kotlin.math.sin(d / 40) }   // GPS 平滑后的残余起伏
        assertTrue(g.changes.none { it.second == ClimbDetector.Change.STARTED })
    }

    @Test fun valleyStartAtClimbFoot() {
        val r = ride(250, h = hill(600.0, 1000.0, 6.0))
        val s = r.feed.detector.start
        assertNotNull(s)
        assertTrue(s.d in 570.0..630.0, "起点 ${s.d}")
    }

    @Test fun profileAlignedAndResent() {
        val r = ride(400, h = hill(300.0, 1500.0, 6.0))
        val first = r.msgs.indexOfFirst { it.second.startsWith("#CS,2,") }
        assertTrue(first > 0 && r.msgs[first - 1].second.startsWith("#CP,"), "坡上第一条 #CS 前先发 #CP")
        // 每条 #CS 的剖面号都等于之前最近一条 #CP 的号
        var pid = -1
        val cps = mutableListOf<Pair<Double, List<Int>>>()
        r.msgs.forEach { (d, m) ->
            val f = m.split(',')
            if (m.startsWith("#CP,")) {
                pid = f[1].toInt()
                val n = f[2].toInt(); val step = f[4].toInt()
                assertTrue(n in 2..48 && step >= 10 && f.size == 5 + n, m)
                val dm = f.drop(5).map { it.toInt() }.runningReduce { a, b -> a + b }
                // 已爬剖面是 6 % 坡：每个间距升 step × 0.06 m
                val g = (dm.last() - dm.first()) / 10.0 / ((n - 1) * step) * 100
                if (d < 1800) assertTrue(g in 5.3..6.7, "剖面坡度 $g：$m")   // 坡顶 1800 m 之后剖面带上了平顶
                cps += d to dm
            }
            if (m.startsWith("#CS,")) assertEquals(pid, f[2].toInt())
        }
        // 已爬每多 20 m 重发：确认在约 880 m，骑到 2000 m → 五十多条
        assertTrue(cps.size in 45..65, "#CP ${cps.size} 条")
        assertTrue(r.msgs.all { it.second.length <= 250 }, "单条最长 ${r.msgs.maxOf { it.second.length }}")
    }

    @Test fun longClimbZoomWindow() {
        val r = ride(1800, h = hill(100.0, 8000.0, 5.0))
        val last = r.msgs.last { it.second.startsWith("#CP,") }.second.split(',')
        val start = last[3].toInt(); val step = last[4].toInt(); val n = last[2].toInt()
        assertTrue(start > 0, "超过 5 km 后剖面不从坡起点开始")
        assertTrue((n - 1) * step in 1900..2100, "放大窗 ${(n - 1) * step} m")
    }

    @Test fun uTurnClearsWithoutSummit() {
        // 6 % 往北爬 1000 m，原路掉头下：作废，不发 #CS,3
        val turn = 1300.0
        val r = ride(500, pos = { d -> val y = if (d < turn) d else 2 * turn - d; 30.0 + y / 111_000.0 to 120.0 },
            h = { d -> val y = if (d < turn) d else 2 * turn - d; hill(300.0, 1000.0, 6.0)(y) })
        assertTrue(ClimbDetector.Change.STARTED in kinds(r))
        assertTrue(ClimbDetector.Change.CLEARED in kinds(r), "${r.changes}")
        assertTrue(r.msgs.none { it.second.startsWith("#CS,3,") })
        assertTrue(r.msgs.any { it.second == "#CC" })
    }

    @Test fun switchbackKeepsClimbing() {
        // 之字弯：每 200 m 掉一次头，两条腿相距 40 m，一直往上：不作废
        val r = ride(400, pos = { d ->
            val leg = (d / 200).toInt(); val x = d % 200
            30.0 + leg * 40 / 111_000.0 to 120.0 + (if (leg % 2 == 0) x else 200 - x) / 96_000.0
        }, h = hill(100.0, 1500.0, 7.0))
        assertTrue(ClimbDetector.Change.STARTED in kinds(r))
        assertTrue(ClimbDetector.Change.CLEARED !in kinds(r), "${r.changes}")
    }

    @Test fun stopOnClimbPausesThenTimesOut() {
        // 坡上停 5 分钟：状态不变；停 21 分钟：结束本坡（作废）
        fun run(stopS: Int) = ride(300 + stopS + 50, kmh = { i -> if (i in 250 until 250 + stopS) 0.0 else 18.0 }, h = hill(100.0, 2000.0, 6.0))
        val short = run(300)
        assertTrue(ClimbDetector.Change.CLEARED !in kinds(short), "${short.changes}")
        assertTrue(short.msgs.filter { it.second.startsWith("#CS,2,") }.size > 300, "停车时也每秒发 #CS")
        val long = run(21 * 60)
        assertTrue(ClimbDetector.Change.CLEARED in kinds(long), "${long.changes}")
    }

    @Test fun phoneFeedSendsClimbOnlyInBike() {
        val f = PhoneFeed()
        val all = mutableListOf<String>()
        var d = 0.0
        for (i in 0 until 300) {
            d += 5
            val alt = hill(200.0, 1200.0, 6.0)(d)
            f.onPressure(i * 1000L, 1013.25 * Math.pow(1 - alt / 44330.0, 5.255))
            all += f.onFix(Fix(i * 1000L, 0, 30.0 + d / 111_000.0, 120.0, alt, 18.0, 0.0, 5.0, 12), Mode.BIKE)
        }
        assertTrue(all.any { it.startsWith("#CS,2,") } && all.any { it.startsWith("#CP,") })
        assertEquals(ClimbPhase.CLIMBING, f.snap.climb?.phase)
        // 换到摩托：立刻 #CC
        val out = f.onFix(Fix(300_000, 0, 30.0 + (d + 5) / 111_000.0, 120.0, 130.0, 18.0, 0.0, 5.0, 12), Mode.MOTO)
        assertTrue("#CC" in out, "$out")
        assertTrue(out.none { it.startsWith("#CS") })
    }
}
