package io.github.pathgao.s3gate.core.nav

import io.github.pathgao.s3gate.core.gate.proto.MotoNav

/** 一个点（GCJ-02，导航引擎给的坐标都是 GCJ-02；仪表那边一律平面米，转换在 [io.github.pathgao.s3gate.core.geo.PosFrame]） */
data class LatLon(val lat: Double, val lon: Double)

/**
 * 导航引擎（高德 AMapNavi 或模拟）报上来的事，[NavBridge] 的输入。时间 [t] 是手机单调时钟毫秒。
 * 字段名对着高德回调写（`NaviInfo`、`AMapNaviLocation`、`showLaneInfo`…），但这里不依赖高德，模拟导航、单测都用它
 */
sealed interface NavEvent {
    val t: Long

    /** 算好一条路线（开始导航、偏航重算后）。[pts] 路线折线；[lights] 红绿灯位置；[jams] 路况（离起点米数） */
    data class Route(override val t: Long, val pts: List<LatLon>, val lengthM: Int, val lights: List<LatLon> = emptyList(),
                     val jams: List<MotoNav.Jam> = emptyList()) : NavEvent

    /**
     * `onNaviInfoUpdate`（约 1 Hz）。[icon] 是高德 IconType；[stepRemainM] 到下一个路口；[pathRemainM]/[pathRemainS] 全程剩余；
     * [lights] 剩余红绿灯数；[nextRoad] 下一条路名，[curRoad] 当前路名
     */
    data class Info(override val t: Long, val icon: Int, val stepRemainM: Int, val pathRemainM: Int, val pathRemainS: Int,
                    val lights: Int, val nextRoad: String?, val curRoad: String?) : NavEvent

    /** `onLocationChange`：位置、速度 m/s、朝向 */
    data class Loc(override val t: Long, val pos: LatLon, val speedMps: Float, val bearing: Float) : NavEvent

    /** `showLaneInfo`：每车道背景方向码、推荐方向码（高德 backgroundLane / frontLane，255 = 无效） / 收起是空表 */
    data class Lanes(override val t: Long, val bg: List<Int>, val front: List<Int>) : NavEvent

    /** 前方电子眼（`updateCameraInfo`，巡航时 `onUpdateAimlessModeElecCameraInfo`）。[icon] 已换成协议的 0–15 */
    data class Cameras(override val t: Long, val cams: List<Cam>) : NavEvent
    data class Cam(val pos: LatLon, val icon: Int, val limit: Int, val distM: Int)

    /**
     * 道路安全提示（G1，`OnUpdateTrafficFacility`，导航和巡航都有）。[icon] 已换成协议的 16–25（[Facility.icon]）。
     * [replace] 为真是整张表（数组回调，空表 = 前方没有了），为假是单个更新（按位置合并）。20 秒没再报的自动去掉
     */
    data class Facilities(override val t: Long, val items: List<Cam>, val replace: Boolean) : NavEvent

    /** 巡航开始 / 结束（G6，不设目的地，只给电子眼、限速、安全提示） */
    data class Cruise(override val t: Long, val on: Boolean) : NavEvent

    /** 路况更新（`onTrafficStatusUpdate` 后取路线的路况） */
    data class Traffic(override val t: Long, val jams: List<MotoNav.Jam>) : NavEvent

    /** 偏航 / 拥堵重算开始（on），算完（off） */
    data class Rerouting(override val t: Long, val on: Boolean) : NavEvent
    /** 有更快的路线，省 [min] 分钟；[min] ≤ 0 = 收起（用户换了路线或拒绝） */
    data class Faster(override val t: Long, val min: Int) : NavEvent
    data class GpsWeak(override val t: Long, val weak: Boolean) : NavEvent
    /** 到了用户加的途经点 */
    data class Waypoint(override val t: Long) : NavEvent
    /** 到达终点（或模拟导航跑完） */
    data class Arrived(override val t: Long) : NavEvent
    /** 用户结束导航 */
    data class Ended(override val t: Long) : NavEvent
}

/** 高德 IconType（com.amap.api.navi.enums.IconType，11.3.100 jar 里 javap 核对）→ 协议方向码和角度（协议 2.1） */
object Maneuver {
    fun of(icon: Int): Pair<MotoNav.Dir, Int?> = when (icon) {
        2, 61, 63, 21 -> MotoNav.Dir.L to null            // 左转、左转横穿、横穿左转、环岛左
        3, 62, 64, 22 -> MotoNav.Dir.R to null
        4, 59, 65 -> MotoNav.Dir.SL to null               // 左前、左斜、左合流
        5, 60, 66, 11, 12 -> MotoNav.Dir.SR to null       // 右前、右斜、右合流、进出环岛（右侧通行，逆时针环岛先右转）
        6 -> MotoNav.Dir.L to -135                        // 左后：协议说无路线时给 ∓135
        7 -> MotoNav.Dir.R to 135
        8, 24 -> MotoNav.Dir.U to null                    // 左掉头、环岛掉头（逆时针绕回来是左掉头）
        19, 28 -> MotoNav.Dir.U to 180                    // 右掉头、左侧通行环岛掉头：U 带正角度（S3 扩展）
        25 -> MotoNav.Dir.L to null; 26 -> MotoNav.Dir.R to null
        17, 18 -> MotoNav.Dir.SL to null                  // 左侧环岛进出
        else -> MotoNav.Dir.S to null                     // 直行、环岛直行、到达途经点/收费站/隧道…都当直行（到达终点单独发 A,0）
    }

    /**
     * 环岛 `#SC`（协议 2.17）：11/12 进出环岛（逆时针）、17/18 左侧环岛进出（顺时针）不知道出口；
     * 21–24 逆时针环岛左/右/直/掉头，25–28 顺时针。高德不给出口序号和出口角度（11.3.100 的 NaviInfo、AMapNaviStep 都没有），
     * 出口转角按图标取 ±90/0/±180。不是环岛给 [MotoNav.RING_OFF]
     */
    fun ring(icon: Int): String = when (icon) {
        11, 12 -> MotoNav.ring(MotoNav.Ring.CCW)
        17, 18 -> MotoNav.ring(MotoNav.Ring.CW)
        21 -> MotoNav.ring(MotoNav.Ring.CCW, -90)
        22 -> MotoNav.ring(MotoNav.Ring.CCW, 90)
        23 -> MotoNav.ring(MotoNav.Ring.CCW, 0)
        24 -> MotoNav.ring(MotoNav.Ring.CCW, -180)
        25 -> MotoNav.ring(MotoNav.Ring.CW, -90)
        26 -> MotoNav.ring(MotoNav.Ring.CW, 90)
        27 -> MotoNav.ring(MotoNav.Ring.CW, 0)
        28 -> MotoNav.ring(MotoNav.Ring.CW, 180)
        else -> MotoNav.RING_OFF
    }

    /** 路名栏的动词：直行「沿 X 直行」，其余「进入 X」 */
    fun roadText(dir: MotoNav.Dir, next: String?, cur: String?): String? = when {
        dir == MotoNav.Dir.S -> (cur ?: next)?.takeIf { it.isNotBlank() && it != "无名道路" }?.let { "沿 $it 直行" }
        else -> next?.takeIf { it.isNotBlank() && it != "无名道路" }?.let { "进入 $it" }
    }
}
