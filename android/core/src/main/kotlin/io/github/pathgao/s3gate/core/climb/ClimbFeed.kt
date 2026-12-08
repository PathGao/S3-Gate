package io.github.pathgao.s3gate.core.climb

import io.github.pathgao.s3gate.core.gate.proto.ClimbStatus
import io.github.pathgao.s3gate.core.gate.proto.GateCodec
import kotlin.math.ceil
import kotlin.math.max
import kotlin.math.roundToInt

/**
 * 爬坡一期发给仪表的消息（docs/free-climb.md 4.7、4.9、第 6 节）：
 *
 * - 进入 CLIMBING：先发 `#CP`（坡起点到当前位置的已爬剖面），再发 `#CS,2`，仪表自动切到 bike_climb
 * - 坡上每次定位（1 Hz）发 `#CS,2`；已爬每多 [PROFILE_RESEND_M]（20 m）换一个剖面号重发 `#CP`（仪表剖面画到最近一条 `#CP` 为止，重发勤一点，剖面末端和当前位置之间的空当就小）
 * - 登顶（SUMMIT）：发到最高点为止的剖面，`#CS,3` 每秒一次共 10 秒，然后 `#CC`
 * - 作废（掉头、停车超时、距离清零、离开自行车模式）：立刻 `#CC`，不显示登顶
 *
 * 一期手机不知道坡有多长：`#CS` 的坡长、均坡填已爬部分，剩余距离、剩余爬升、剩余均坡和共 M 段填 -1，距起点填 0。
 * 剖面：已爬不超过 5 km 时从坡起点画到当前位置（≤ 48 点，间距取 5 m 的整数倍、至少 10 m）；超过 5 km 改画身后 2 km 的放大窗（Q5，
 * 一期没有前方，只有「当前位置前后 2 km」的后一半）。
 */
class ClimbFeed(val detector: ClimbDetector = ClimbDetector()) {
    private var pid = 0
    private var sentLen: Double? = null
    private var active = false

    /** 每次定位调；[bike] 不在自行车模式时坡上会立刻收掉 */
    fun onSample(tMs: Long, distM: Double, altM: Double?, kmh: Double, hasBaro: Boolean, lat: Double?, lon: Double?, bike: Boolean): List<String> {
        if (!bike || altM == null) {
            if (!bike && (active || detector.phase != ClimbPhase.IDLE)) { detector.reset(); return clearMsgs() }
            return emptyList()
        }
        val ch = detector.update(tMs, distM, altM, kmh, hasBaro, lat, lon)
        val out = mutableListOf<String>()
        when (ch) {
            ClimbDetector.Change.STARTED -> { active = true; sentLen = null }
            ClimbDetector.Change.SUMMIT -> sentLen = null   // 剖面画到最高点
            ClimbDetector.Change.ENDED, ClimbDetector.Change.CLEARED -> return clearMsgs()
            else -> {}
        }
        if (!active) return out
        val snap = detector.snap()
        val len = snap.doneM
        if (sentLen.let { it == null || (detector.phase == ClimbPhase.CLIMBING && len - it >= PROFILE_RESEND_M) }) {
            profile()?.let { out += it; sentLen = len }
        }
        out += GateCodec.climb(status())
        return out
    }

    /** 重来（开始记录）：坡号清零；正在坡上就发 #CC */
    fun reset(): List<String> { detector.reset(); return clearMsgs() }

    private fun clearMsgs(): List<String> {
        val was = active
        active = false; sentLen = null
        return if (was) listOf(GateCodec.CLIMB_CLEAR) else emptyList()
    }

    /** 当前 `#CS` 的各项 */
    fun status(): ClimbStatus {
        val s = detector.snap()
        val len = s.doneM.roundToInt()
        return ClimbStatus(detector.phase.code, pid, s.idx, -1, len, (s.avgPct * 10).roundToInt(), len, -1, -1, -1, 0)
    }

    /** 新剖面号的 `#CP`；点不够两个返回 null */
    private fun profile(): String? {
        val all = detector.climbPoints()
        val s = detector.start ?: return null
        val end = if (detector.phase == ClimbPhase.SUMMIT) detector.top!!.d else all.lastOrNull()?.d ?: return null
        val len = end - s.d
        val from = if (len > ZOOM_AFTER_M) len - ZOOM_BACK_M else 0.0
        val span = len - from
        val step = max(MIN_STEP_M, ceil(span / (GateCodec.PROFILE_MAX - 1) / 5.0).toInt() * 5)
        val start = (ceil(from / step) * step).toInt()
        val n = minOf(GateCodec.PROFILE_MAX, ((len - start) / step).toInt() + 1)
        if (n < 2) return null
        val dm = (0 until n).map { i -> (heightAt(all, s.d + start + i * step) * 10).roundToInt() }
        pid = pid % 30000 + 1
        return GateCodec.profile(pid, start, step, dm)
    }

    companion object {
        const val PROFILE_RESEND_M = 20.0
        const val MIN_STEP_M = 10
        const val ZOOM_AFTER_M = 5000.0
        const val ZOOM_BACK_M = 2000.0

        /** 采样点上 d 处的高程，线性插值 */
        fun heightAt(pts: List<ClimbPt>, d: Double): Double {
            if (d <= pts.first().d) return pts.first().h
            for (i in 1 until pts.size) if (pts[i].d >= d) {
                val a = pts[i - 1]; val b = pts[i]
                return if (b.d == a.d) b.h else a.h + (b.h - a.h) * (d - a.d) / (b.d - a.d)
            }
            return pts.last().h
        }
    }
}
