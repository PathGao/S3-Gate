/*
 * 改自 OpenRide android/core/src/main/kotlin/io/github/pathgao/openride/core/sensor/Pairing.kt（提交 2812376），
 * Apache License 2.0。改动：「码表回 SensorList」换成「仪表回 G,B」；配对目标带传感器类和 MAC（设计文档 4.4）。
 */
package io.github.pathgao.s3gate.core.sensor

import io.github.pathgao.s3gate.core.gate.proto.SensorKind
import io.github.pathgao.s3gate.core.state.Step

/**
 * S6 传感器页的界面状态。传感器由仪表连接，手机只扫描给用户选、再用 `#SB` 告诉仪表连哪个（设计文档 BK2、D2），
 * 这里管的是「手机这一侧现在在做什么」。同一时刻只绑定一个。
 *
 * 绑定结果是异步的（仪表回 `G,B` 或超时），带发起时的代号 [request]，停止搜索、断开仪表后到的结果拒绝。
 */
data class Pairing(
    val state: State = State.UNAVAILABLE,
    /** 正在扫描的类（扫描列表只显示这一类的广播） */
    val kind: SensorKind? = null,
    /** 正在绑定或刚绑完的那个传感器的 MAC */
    val target: String? = null,
    val request: Long = 0,
    /** 绑定前是否在搜索：绑完回到搜索还是空闲 */
    val resumeScan: Boolean = false,
) {
    enum class State { UNAVAILABLE, IDLE, SCANNING, PAIRING, PAIRED, FAILED }

    sealed interface Event {
        data object LinkUp : Event
        data object LinkDown : Event
        data class StartScan(val kind: SensorKind) : Event
        data object StopScan : Event
        data class Pair(val kind: SensorKind, val mac: String) : Event
        data class PairResult(val request: Long, val ok: Boolean) : Event
        /** 已绑定、绑定失败的提示看过了 */
        data object Dismiss : Event
    }

    fun on(e: Event): Step<Pairing> = when (e) {
        Event.LinkDown -> Step.Ok(Pairing(State.UNAVAILABLE, request = request + 1))
        Event.LinkUp -> if (state == State.UNAVAILABLE) Step.Ok(copy(state = State.IDLE)) else no("仪表已经连着")
        is Event.StartScan -> when (state) {
            State.IDLE, State.PAIRED, State.FAILED -> Step.Ok(copy(state = State.SCANNING, kind = e.kind, target = null))
            State.UNAVAILABLE -> no("仪表没连上")
            State.SCANNING -> if (e.kind != kind) Step.Ok(copy(kind = e.kind)) else no("已经在搜索")
            State.PAIRING -> no("正在绑定，等它结束")
        }
        Event.StopScan -> when (state) {
            State.SCANNING -> Step.Ok(copy(state = State.IDLE, kind = null))
            State.PAIRING -> Step.Ok(copy(state = State.IDLE, kind = null, target = null, request = request + 1, resumeScan = false))
            else -> no("没有在搜索")
        }
        is Event.Pair -> when (state) {
            State.IDLE, State.SCANNING, State.FAILED, State.PAIRED ->
                Step.Ok(Pairing(State.PAIRING, e.kind, e.mac.uppercase(), request + 1, resumeScan = state == State.SCANNING || (resumeScan && state != State.IDLE)))
            State.PAIRING -> no("一次只绑定一个")
            State.UNAVAILABLE -> no("仪表没连上")
        }
        is Event.PairResult ->
            if (state != State.PAIRING || e.request != request) no("过期的绑定结果")
            else Step.Ok(copy(state = if (e.ok) State.PAIRED else State.FAILED))
        Event.Dismiss -> when (state) {
            State.PAIRED, State.FAILED -> Step.Ok(copy(state = if (resumeScan) State.SCANNING else State.IDLE, target = null))
            else -> no("没有要关掉的提示")
        }
    }

    private fun no(why: String) = Step.Rejected(why)
}
