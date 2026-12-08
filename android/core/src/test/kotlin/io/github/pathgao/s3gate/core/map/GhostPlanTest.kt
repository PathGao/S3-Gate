package io.github.pathgao.s3gate.core.map

import io.github.pathgao.s3gate.core.nav.LatLon
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

/** 原路线和 `C` 的先后（PhoneHub 的用法）：发到仪表的顺序记在 [wire] 里，最后一条决定仪表上有没有原路线 */
class GhostPlanTest {
    private val share = listOf(LatLon(30.25, 120.16), LatLon(30.26, 120.17), LatLon(30.27, 120.17))
    private val plan = GhostPlan()
    private val wire = mutableListOf<String>()

    /** PhoneHub.pushGhost 的样子 */
    private fun push(frame: Int? = 7) {
        when (val a = plan.next(true, frame)) {
            GhostPlan.Act.None -> {}
            GhostPlan.Act.Off -> wire += "#o"
            is GhostPlan.Act.Send -> { wire += "M4@${a.frame}"; plan.sent(a.frame) }
        }
    }

    /** PhoneHub.out 发出一条 `C` 之后 */
    private fun clear() {
        wire += "C"
        if (plan.cleared()) push()
    }

    /** 仪表最后有没有原路线：`C`、`#o` 清掉，type 4 放上 */
    private fun gateHasGhost() = wire.lastOrNull { it == "C" || it == "#o" || it.startsWith("M4") }?.startsWith("M4") == true

    @Test fun lateClearFromOldNavResendsGhost() {
        // 导航中直接选分享路线开新导航：新路线的 type 4 先发出去
        plan.set(share); push()
        assertEquals(listOf("M4@7"), wire)
        // 旧导航的结束晚到，`C` 排在 type 4 后面：仪表清掉了，要再发一份
        clear()
        assertEquals(listOf("M4@7", "C", "M4@7"), wire)
        assertTrue(gateHasGhost())
    }

    @Test fun clearBeforeGhostNeedsNoResendButStillWorks() {
        clear()   // 旧导航先结束
        plan.set(share); push()
        assertEquals(listOf("C", "M4@7"), wire)
        assertTrue(gateHasGhost())
    }

    @Test fun stopNavDoesNotResend() {
        plan.set(share); push()
        // 结束导航：先撤原路线，再走 `C`
        plan.set(null)
        clear()
        push()
        assertEquals(listOf("M4@7", "C", "#o"), wire)
        assertFalse(gateHasGhost())
    }

    @Test fun nonShareNavAfterShareNavDropsGhost() {
        plan.set(share); push()
        // 开一个不是分享路线的导航：先撤，旧导航的 `C` 晚到也不会把旧原路线带回来
        plan.set(null); push()
        clear()
        assertEquals(listOf("M4@7", "#o", "C"), wire)
        assertFalse(gateHasGhost())
    }

    @Test fun noCapNoFrame() {
        plan.set(share)
        assertEquals(GhostPlan.Act.None, plan.next(false, 7))
        assertEquals(GhostPlan.Act.None, plan.next(true, null))
        push(); push()
        assertEquals(listOf("M4@7"), wire, "同一坐标系不重复发")
        push(9)
        assertEquals(listOf("M4@7", "M4@9"), wire, "坐标系变了重发")
        assertFalse(GhostPlan().cleared(), "没有原路线时 `C` 不触发重发")
    }
}
