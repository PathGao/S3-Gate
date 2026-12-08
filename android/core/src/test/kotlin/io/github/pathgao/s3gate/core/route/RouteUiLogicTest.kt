package io.github.pathgao.s3gate.core.route

import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.nav.LinkChip
import io.github.pathgao.s3gate.core.nav.SimSpeed
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

/** oil-ui 评审 V4、V5、V7、V8、V9、V12、V13 的纯逻辑 */
class RouteUiLogicTest {
    private val a = NamedPt("A", 30.25, 120.15)
    private val b = NamedPt("B", 30.26, 120.16)

    @Test fun autoCalcOnlyWhenInputsChange() {
        val k = RoutePlan.Key(Mode.MOTO, true, null, emptyList(), b)
        assertTrue(RoutePlan.shouldAutoCalc(null, k, navigating = false))
        assertFalse(RoutePlan.shouldAutoCalc(k, k, navigating = false), "同一组输入不重复算")
        assertFalse(RoutePlan.shouldAutoCalc(null, k.copy(dest = null), navigating = false), "没终点不算")
        assertFalse(RoutePlan.shouldAutoCalc(null, k, navigating = true), "导航中不算")
        assertTrue(RoutePlan.shouldAutoCalc(k, k.copy(mode = Mode.CAR), false), "换车型重算")
        assertTrue(RoutePlan.shouldAutoCalc(k, k.copy(noHighway = false), false), "开关高速重算")
        assertTrue(RoutePlan.shouldAutoCalc(k, k.copy(vias = listOf(a)), false), "加途经点重算")
        assertTrue(RoutePlan.shouldAutoCalc(k, k.copy(from = a), false), "换起点重算")
    }

    @Test fun awayText() {
        assertNull(RoutePlan.awayText(null, b), "没定位不写距离")
        assertEquals("离你 1.5 km", RoutePlan.awayText(a, b))
        assertEquals("离你 0 m", RoutePlan.awayText(a, a))
        assertEquals("离你 1105 km", RoutePlan.awayText(a, NamedPt("C", 40.25, 120.15)), "100 km 以上不带小数")
    }

    @Test fun motoWithoutPermissionSuggestsCar() {
        val e = CalcFailure(16, "原始算路类型为：1原始引擎错误码为：2开平错误码为：13rest服务错误码：10012")
        val x = RouteError.calc(e, Mode.MOTO)
        assertEquals("这条路摩托算不出来", x.title)
        assertEquals(RouteError.Fix.USE_CAR, x.fix)
        assertTrue(x.detail!!.contains("10012"), "错误码收进详情")
        // 汽车同样没权限：不再建议换汽车
        assertEquals(RouteError.Fix.RETRY, RouteError.calc(e, Mode.CAR).fix)
    }

    @Test fun calcErrorsInPlainWords() {
        assertEquals("没网，连上网后再算", RouteError.calc(CalcFailure(2, null), Mode.CAR).title)
        assertEquals("起点到终点太远，算不了", RouteError.calc(CalcFailure(20, null), Mode.CAR).title)
        assertTrue(RouteError.calc(CalcFailure(11, null), Mode.CAR).title.startsWith("这几个点之间找不到能走的路"))
        assertEquals("还没定位到，等手机定位好再算", RouteError.calc(CalcRefused("拒绝"), Mode.BIKE).title)
        assertEquals("算路没回音，网络可能不好", RouteError.calc(IllegalStateException("算路超时（30 秒没回音）"), Mode.CAR).title)
        assertEquals("没算出路线", RouteError.calc(CalcFailure(19, null), Mode.CAR).title)
        // 人话里不带错误码和品牌名
        listOf(2, 3, 11, 13, 16, 19, 20).forEach { c ->
            val t = RouteError.calc(CalcFailure(c, "x"), Mode.MOTO).title
            assertFalse(t.any { it.isDigit() } || "高德" in t, t)
        }
    }

    @Test fun searchErrors() {
        assertEquals("没网，连上后再搜", RouteError.search(SearchFailure(1804)).title)
        assertEquals("搜索失败（错误码 1804）", RouteError.search(SearchFailure(1804)).detail)
        assertEquals("搜索没成功", RouteError.search(SearchFailure(3003)).title)
        assertEquals("没搜到「火星基地」，换个说法试试", RouteError.noResult(" 火星基地 "))
    }

    @Test fun simSpeedCycles() {
        assertEquals(listOf(40, 60, 100, 20), SimSpeed.STEPS.map(SimSpeed::next))
        assertEquals(40, SimSpeed.next(36), "旧的 36 跳到 40")
        assertTrue(SimSpeed.START in SimSpeed.STEPS)
    }

    @Test fun linkChip() {
        val c = LinkChip()
        assertNull(c.on(paired = true, connected = true, now = 0), "一直连着不显示")
        assertEquals(LinkChip.Show.LOST, c.on(true, false, 1_000))
        assertEquals(LinkChip.Show.LOST, c.on(true, false, 5_000))
        assertEquals(LinkChip.Show.BACK, c.on(true, true, 6_000))
        assertEquals(LinkChip.Show.BACK, c.on(true, true, 7_900))
        assertNull(c.on(true, true, 8_000), "2 秒后消失")
        assertNull(LinkChip().on(paired = false, connected = false, now = 0), "没配对过仪表不显示")
    }
}
