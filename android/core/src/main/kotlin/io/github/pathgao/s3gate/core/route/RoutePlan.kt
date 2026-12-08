package io.github.pathgao.s3gate.core.route

import io.github.pathgao.s3gate.core.gate.proto.Mode
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.hypot

/**
 * 选路页（G7）的纯逻辑：各车型的算路策略、路线对比的文字和标签、途经点上限、最近去过。
 * 算路本身在 App 的 RoutePlanner（高德导航 SDK 的算路接口，不用 Web 服务）。
 */
object RoutePlan {
    /** 用户最多加几个途经点 */
    const val MAX_VIAS = 3
    /** 最多对比几条 */
    const val MAX_OPTIONS = 3

    /**
     * 驾车算路的选项，对应高德 `AMapNavi.strategyConvert(躲拥堵, 不走高速, 少收费, 高速优先, 多路线)`。
     * 骑行（自行车）不用这个：走骑行算路，只分单条 / 多条。
     */
    data class Strategy(val avoidJam: Boolean, val noHighway: Boolean, val avoidToll: Boolean, val preferHighway: Boolean, val multiple: Boolean)

    /** 「不走高速」开关的默认值：摩托默认开（国内多数高速禁摩），汽车默认关；自行车没有这个开关 */
    fun defaultNoHighway(m: Mode) = m == Mode.MOTO

    /** 自行车不显示「不走高速」 */
    fun hasHighwaySwitch(m: Mode) = m != Mode.BIKE

    /**
     * 摩托：躲拥堵 + 按开关不走高速（车型 11 摩托车，SDK 自己避开禁摩路段）；汽车：躲拥堵 + 按开关；
     * 都要多路线对比。按分享路线跟随（有途经点串起来）时只要一条。
     */
    fun strategy(m: Mode, noHighway: Boolean, multiple: Boolean = true) =
        Strategy(avoidJam = true, noHighway = noHighway && m != Mode.BIKE, avoidToll = false, preferHighway = false, multiple = multiple)

    /** 一条候选路线 */
    data class Option(val id: Int, val lengthM: Int, val timeS: Int, val lights: Int, val tollYuan: Int, val label: String? = null)

    /** 最多留 [MAX_OPTIONS] 条（保持高德给的顺序，第一条是它推荐的），按时间、路程、红绿灯打标签 */
    fun options(all: List<Option>): List<Option> {
        val l = all.take(MAX_OPTIONS)
        if (l.size < 2) return l.map { it.copy(label = "推荐") }
        val fast = l.minBy { it.timeS }.id
        val short = l.minBy { it.lengthM }.id
        val fewLights = l.minBy { it.lights }.id.takeIf { id -> l.count { it.lights == l.first { o -> o.id == id }.lights } == 1 }
        return l.mapIndexed { i, o ->
            o.copy(label = when (o.id) {
                fast -> "最快"; short -> "最短"; fewLights -> "红绿灯少"
                else -> if (i == 0) "推荐" else "方案 ${i + 1}"
            })
        }
    }

    fun timeText(s: Int): String {
        val m = (s + 59) / 60
        return if (m < 60) "$m 分钟" else "${m / 60} 小时 ${m % 60} 分"
    }

    fun distText(m: Int) = if (m < 1000) "$m m" else "%.1f km".format(java.util.Locale.US, m / 1000.0)

    fun tollText(yuan: Int) = if (yuan <= 0) "不收费" else "收费 $yuan 元"

    /** 「38 分钟 · 21.4 km · 12 个红绿灯 · 不收费」 */
    fun summary(o: Option) = "${timeText(o.timeS)} · ${distText(o.lengthM)} · ${o.lights} 个红绿灯 · ${tollText(o.tollYuan)}"

    /** 加途经点：满了或和已有的（含目的地）在 50 米内重复就不加，返回 null */
    fun addVia(vias: List<NamedPt>, p: NamedPt, dest: NamedPt?): List<NamedPt>? {
        if (vias.size >= MAX_VIAS) return null
        if ((vias + listOfNotNull(dest)).any { near(it, p) }) return null
        return vias + p
    }

    fun near(a: NamedPt, b: NamedPt, m: Double = 50.0) =
        hypot((a.lon - b.lon) * cos(a.lat * Math.PI / 180) * 111_320.0, (a.lat - b.lat) * 110_574.0) <= m

    /** 两点直线距离（米），近距离平面近似 */
    fun meters(a: NamedPt, b: NamedPt) =
        hypot((a.lon - b.lon) * cos(a.lat * Math.PI / 180) * 111_320.0, (a.lat - b.lat) * 110_574.0)

    /** 搜索结果、最近去过那一行的「离你 3.2 km」；没定位时 null（界面不显示距离） */
    fun awayText(here: NamedPt?, p: NamedPt): String? = here?.let {
        val m = meters(it, p).toInt()
        "离你 " + if (m >= 100_000) "${m / 1000} km" else distText(m)
    }

    /** 决定算哪条路的全部输入：任何一项变了，旧结果作废、要重算 */
    data class Key(val mode: Mode, val noHighway: Boolean, val from: NamedPt?, val vias: List<NamedPt>, val dest: NamedPt?)

    /**
     * 自动算路（V7）：有终点、没在导航、输入和上次算的那次不一样时才算。
     * 选终点、加删途经点、换车型、开关高速、换起点都会让 [now] 变；同一组输入不重复算（失败后由「重试」按钮手动再算）
     */
    fun shouldAutoCalc(last: Key?, now: Key, navigating: Boolean) = now.dest != null && !navigating && now != last
}

/**
 * 最近去过（G7）：开始导航的目的地，新的在前，最多 [MAX] 个；同名且 50 米内的算同一个。
 * 存成一行一个 `名字\t地址\t纬度\t经度`（GCJ-02），名字地址里的制表符、换行换成空格。
 */
object Recents {
    const val MAX = 8

    data class Item(val name: String, val address: String?, val lat: Double, val lon: Double) {
        val pt get() = NamedPt(name, lat, lon)
    }

    fun push(list: List<Item>, p: Item): List<Item> =
        (listOf(p) + list.filterNot { it.name == p.name && RoutePlan.near(it.pt, p.pt) || abs(it.lat - p.lat) < 1e-6 && abs(it.lon - p.lon) < 1e-6 }).take(MAX)

    fun encode(list: List<Item>): String = list.joinToString("\n") { "${clean(it.name)}\t${clean(it.address ?: "")}\t${it.lat}\t${it.lon}" }

    fun decode(s: String?): List<Item> = s.orEmpty().lines().mapNotNull { line ->
        val f = line.split('\t')
        if (f.size < 4) return@mapNotNull null
        val lat = f[2].toDoubleOrNull() ?: return@mapNotNull null
        val lon = f[3].toDoubleOrNull() ?: return@mapNotNull null
        Item(f[0], f[1].ifBlank { null }, lat, lon)
    }.take(MAX)

    private fun clean(s: String) = s.replace('\t', ' ').replace('\n', ' ').replace('\r', ' ')
}
