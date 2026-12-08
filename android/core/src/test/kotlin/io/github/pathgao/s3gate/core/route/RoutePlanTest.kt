package io.github.pathgao.s3gate.core.route

import io.github.pathgao.s3gate.core.gate.proto.Mode
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class RoutePlanTest {
    @Test fun strategyPerMode() {
        assertTrue(RoutePlan.defaultNoHighway(Mode.MOTO))
        assertFalse(RoutePlan.defaultNoHighway(Mode.CAR))
        assertFalse(RoutePlan.hasHighwaySwitch(Mode.BIKE))
        val moto = RoutePlan.strategy(Mode.MOTO, noHighway = true)
        assertTrue(moto.noHighway && moto.avoidJam && moto.multiple && !moto.avoidToll && !moto.preferHighway)
        assertFalse(RoutePlan.strategy(Mode.CAR, noHighway = false).noHighway)
        assertFalse(RoutePlan.strategy(Mode.BIKE, noHighway = true).noHighway)
        assertFalse(RoutePlan.strategy(Mode.MOTO, true, multiple = false).multiple)
    }

    @Test fun optionsLabelsAndCap() {
        val all = listOf(
            RoutePlan.Option(11, 21_400, 2_280, 12, 0),
            RoutePlan.Option(12, 19_800, 2_700, 15, 0),
            RoutePlan.Option(13, 25_000, 2_400, 6, 10),
            RoutePlan.Option(14, 30_000, 3_000, 20, 0),
        )
        val o = RoutePlan.options(all)
        assertEquals(3, o.size)
        assertEquals(listOf("最快", "最短", "红绿灯少"), o.map { it.label })
        assertEquals("38 分钟 · 21.4 km · 12 个红绿灯 · 不收费", RoutePlan.summary(o[0]))
        assertEquals("收费 10 元", RoutePlan.tollText(10))
        assertEquals("1 小时 5 分", RoutePlan.timeText(3_900))
        assertEquals("850 m", RoutePlan.distText(850))
        assertEquals(listOf("推荐"), RoutePlan.options(all.take(1)).map { it.label })
    }

    @Test fun viasLimitAndDedup() {
        val dest = NamedPt("终点", 30.0, 120.0)
        var v = emptyList<NamedPt>()
        for (i in 1..3) v = assertNotNull(RoutePlan.addVia(v, NamedPt("v$i", 30.0 + i * 0.01, 120.0), dest))
        assertNull(RoutePlan.addVia(v, NamedPt("v4", 30.5, 120.0), dest))                       // 满了
        assertNull(RoutePlan.addVia(v.take(1), NamedPt("近", 30.0102, 120.0), dest))            // 和 v1 重复
        assertNull(RoutePlan.addVia(emptyList(), NamedPt("终点旁", 30.0001, 120.0), dest))       // 和终点重复
    }

    @Test fun recentsPushDedupAndRoundTrip() {
        var l = emptyList<Recents.Item>()
        for (i in 1..10) l = Recents.push(l, Recents.Item("地点$i", "地址\t$i", 30.0 + i * 0.01, 120.0))
        assertEquals(Recents.MAX, l.size)
        assertEquals("地点10", l[0].name)
        l = Recents.push(l, Recents.Item("地点5", null, 30.05 + 0.0001, 120.0))
        assertEquals("地点5", l[0].name)
        assertEquals(1, l.count { it.name == "地点5" })
        val back = Recents.decode(Recents.encode(l))
        assertEquals(l.map { it.name }, back.map { it.name })
        assertEquals("地址 9", back.first { it.name == "地点9" }.address)
        assertEquals(emptyList(), Recents.decode(null))
        assertEquals(emptyList(), Recents.decode("坏的一行"))
    }
}
