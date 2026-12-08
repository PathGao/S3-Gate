package io.github.pathgao.s3gate.core.map

import io.github.pathgao.s3gate.core.nav.LatLon

/**
 * 原路线（'M' type 4，G16）什么时候发、什么时候撤（协议 2.15「type 4 原路线」）。PhoneHub 用，抽出来好测先后顺序。
 *
 * 仪表收到 `C`（结束导航）会把原路线一起清掉。直接开新导航（不先点结束）时，旧导航的结束是高德异步报回来的，
 * 它发的 `C` 可能晚于新导航的 type 4 到仪表，原路线就被清了。所以每发出一条 `C` 都调 [cleared]：还有生效的原路线就重发。
 */
class GhostPlan {
    /** 现在生效的原路线（WGS-84），null = 不显示 */
    var pts: List<LatLon>? = null
        private set

    /** 仪表上那份用的坐标系编号；0 = 仪表上没有（没发过，或被 `C` 清了） */
    var frame = 0
        private set

    sealed interface Act {
        data object None : Act
        /** 发 `#o`，并丢掉发送记录里的旧 type 4（重连不再补发） */
        data object Off : Act
        /** 按坐标系 [frame] 出一份 type 4 发出去，发出后调 [sent] */
        data class Send(val frame: Int) : Act
    }

    /** 换原路线：给了新的就要重发；null 表示不显示，下一次 [next] 发 `#o` */
    fun set(p: List<LatLon>?) {
        pts = p
        if (p != null) frame = 0
    }

    /** 下一步做什么。[capOk] 是仪表报了能力位 19；[frameId] 是现在的坐标系编号（还没有是 null） */
    fun next(capOk: Boolean, frameId: Int?): Act {
        if (!capOk) return Act.None
        if (pts == null) return if (frame != 0) { frame = 0; Act.Off } else Act.None
        val f = frameId ?: return Act.None
        return if (f == frame) Act.None else Act.Send(f)
    }

    fun sent(f: Int) { frame = f }

    /** 发出了一条 `C`：仪表把原路线清了。还有生效的原路线就返回 true，调用方接着 [next] 重发 */
    fun cleared(): Boolean {
        if (pts == null) return false
        frame = 0
        return true
    }
}
