package io.github.pathgao.s3gate.core.nav

/**
 * 道路安全提示（G1）：高德 `AMapNaviTrafficFacilityInfo.getBroadcastType()` → 协议 `#c` 图标 16–25
 * （16 弯道 17 学校 18 事故多发 19 人行横道 20 陡坡 21 村庄 22 桥 23 落石 24 隧道 25 其他，协议 2.3）。
 *
 * 高德 11.3.100 的 jar 里没有这个类型的枚举类（只有 CameraType），下表按高德公开文档的「交通设施类型」整理，**没在真机核对过**。
 * 认不出的一律给 25（仪表画通用的注意标志），不丢；App 把每种新见到的原始类型号写一行日志（`S3GateFac`），实测后补表。
 * 电子眼类的类型不在这里出图标：导航时电子眼由 `updateCameraInfo` 单独给，重复画会叠两个
 */
object Facility {
    const val OTHER = 25

    private val TABLE: Map<Int, Int> = buildMap {
        listOf(20, 21, 22, 23).forEach { put(it, 16) }   // 向左急弯、向右急弯、反向弯路、连续弯路
        put(16, 17)                                      // 前方学校
        put(12, 18)                                      // 事故易发
        listOf(41, 42).forEach { put(it, 20) }           // 上陡坡、下陡坡
        put(14, 21)                                      // 村庄
        put(34, 22)                                      // 窄桥
        listOf(11, 38).forEach { put(it, 23) }           // 注意落石（左、右）
        put(58, 24)                                      // 隧道
    }

    /** 电子眼一类（测速、监控、专用道、违章摄像）：不当安全提示 */
    private val CAMERA = setOf(4, 5, 26, 27, 30)

    fun isCamera(type: Int) = type in CAMERA

    /** 图标 16–25；认不出的给 [OTHER] */
    fun icon(type: Int): Int = TABLE[type] ?: OTHER

    /** 日志、界面用的名字 */
    fun name(icon: Int): String = when (icon) {
        16 -> "弯道"; 17 -> "学校"; 18 -> "事故多发"; 19 -> "人行横道"; 20 -> "陡坡"
        21 -> "村庄"; 22 -> "桥"; 23 -> "落石"; 24 -> "隧道"; else -> "注意"
    }
}
