package io.github.pathgao.s3gate.nav

import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.nav.LatLon
import io.github.pathgao.s3gate.core.nav.NavEvent

/** 搜索出来的一个地点。[gcj] 是高德坐标（GCJ-02），只在手机上用 */
data class Place(val name: String, val address: String?, val gcj: LatLon)

/**
 * 导航引擎（设计文档 4.2 NavEngine）：高德 [NavEngineAmap] 或演示路线 [NavEngineDemo]。
 * 回调里的坐标都已经转成 WGS-84（仪表内部只用 WGS-84）。[emit]、[status] 可能在任何线程调，由 PhoneHub 转到 GateHub.dispatcher
 */
interface NavEngine {
    /** 开始导航到 [dest]；[from] 给了就从这里算路（模拟导航、没定位时），[simulate] 为真走引擎自己的模拟 */
    fun start(dest: Place, mode: Mode, simulate: Boolean, from: LatLon?, noHighway: Boolean = false)
    fun stop()
    fun close()

    /** 巡航（G6）：不设目的地，只报电子眼、安全提示。不支持返回 false */
    fun startCruise(): Boolean = false
    fun stopCruise() {}
    /** 模拟导航暂停 / 继续、换车速 km/h（G12），只对模拟导航有效 */
    fun pause(on: Boolean) {}
    fun simSpeed(kmh: Int) {}
    /** 换到引擎建议的更快路线（G3）；没有建议或换不了返回 false */
    fun acceptFaster(): Boolean = false
}

/** 引擎报给 PhoneHub 的 */
interface NavSink {
    fun event(e: NavEvent)
    /** 给界面的一句状态（算路中、已换路线…） */
    fun status(s: String?)
    /** 开导航时没算出路线、没能开始导航（V5）：[e] 是 core.route 的 CalcFailure / CalcRefused 或别的异常 */
    fun failed(e: Throwable)
}
