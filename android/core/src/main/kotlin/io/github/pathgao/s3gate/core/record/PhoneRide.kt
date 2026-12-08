/*
 * 改自 OpenRide android/core/src/main/kotlin/io/github/pathgao/openride/core/ride/PhoneRide.kt（提交 2812376），
 * Apache License 2.0。改动：去掉「码表出现」提示和省电模式；加「仪表断开」正交条件（设计文档 4.4）。
 */
package io.github.pathgao.s3gate.core.record

import io.github.pathgao.s3gate.core.state.Step

/**
 * 记录状态（S12，设计文档 2.5、4.4）：IDLE / ACQUIRING / RECORDING / PAUSED / SAVING / SAVED / SAVE_FAILED。
 *
 * 阶段只有 [state] 一个枚举。定位信号、断开的传感器、仪表断开是和阶段正交的条件，单独记，各有进入和退出事件。
 * 保存是异步的，带 [saveJob]；被系统杀掉后由前台服务把没结束的记录补写摘要（[RecordStore.recover]），不续记。
 * 结束即保存，没有「丢弃」（删除在记录详情里做）。
 */
data class PhoneRide(
    val state: State = State.IDLE,
    val gps: Gps = Gps.NONE,
    /** 断开的传感器（类名）。连上后移出 */
    val lostSensors: Set<String> = emptySet(),
    /** 记录中仪表断开了（记录照常，只剩手机 GPS） */
    val gateLost: Boolean = false,
    val saveJob: Long = 0,
) {
    enum class State { IDLE, ACQUIRING, RECORDING, PAUSED, SAVING, SAVED, SAVE_FAILED }
    enum class Gps { NONE, WEAK, OK }

    sealed interface Event {
        /** 有定位权限才发；没有权限时界面停在 IDLE 并说明 */
        data object Start : Event
        /** 不等定位直接开始（室内、隧道口） */
        data object StartWithoutFix : Event
        data class Gnss(val gps: Gps) : Event
        data object Pause : Event
        data object Resume : Event
        data object Stop : Event
        data class Saved(val job: Long) : Event
        data class SaveFailed(val job: Long) : Event
        data object RetrySave : Event
        /** 看完摘要回到空闲 */
        data object Done : Event
        data class SensorLost(val name: String) : Event
        data class SensorBack(val name: String) : Event
        data object GateLost : Event
        data object GateBack : Event
    }

    val active get() = state in setOf(State.ACQUIRING, State.RECORDING, State.PAUSED)

    fun on(e: Event): Step<PhoneRide> = when (e) {
        Event.Start -> if (state == State.IDLE) Step.Ok(PhoneRide(State.ACQUIRING, saveJob = saveJob)) else no("已经在记录")
        Event.StartWithoutFix -> when (state) {
            State.IDLE -> Step.Ok(PhoneRide(State.RECORDING, saveJob = saveJob))
            State.ACQUIRING -> Step.Ok(copy(state = State.RECORDING))
            else -> no("已经在记录")
        }
        is Event.Gnss -> when {
            !active -> no("没在记录，不管定位")
            state == State.ACQUIRING && e.gps != Gps.NONE -> Step.Ok(copy(state = State.RECORDING, gps = e.gps))
            else -> Step.Ok(copy(gps = e.gps))
        }
        Event.Pause -> if (state == State.RECORDING) Step.Ok(copy(state = State.PAUSED)) else no("没在记录")
        Event.Resume -> if (state == State.PAUSED) Step.Ok(copy(state = State.RECORDING)) else no("没有暂停")
        Event.Stop -> when (state) {
            State.ACQUIRING -> Step.Ok(PhoneRide(saveJob = saveJob))  // 还没记录任何东西，不保存
            State.RECORDING, State.PAUSED -> Step.Ok(copy(state = State.SAVING, saveJob = saveJob + 1))
            else -> no("没在记录")
        }
        is Event.Saved -> if (state == State.SAVING && e.job == saveJob) Step.Ok(copy(state = State.SAVED)) else no("过期的保存结果")
        is Event.SaveFailed -> if (state == State.SAVING && e.job == saveJob) Step.Ok(copy(state = State.SAVE_FAILED)) else no("过期的保存结果")
        Event.RetrySave -> if (state == State.SAVE_FAILED) Step.Ok(copy(state = State.SAVING, saveJob = saveJob + 1)) else no("没有保存失败")
        Event.Done -> if (state == State.SAVED) Step.Ok(PhoneRide(saveJob = saveJob)) else no("还没保存好")
        is Event.SensorLost -> if (active) Step.Ok(copy(lostSensors = lostSensors + e.name)) else no("没在记录")
        is Event.SensorBack -> if (e.name in lostSensors) Step.Ok(copy(lostSensors = lostSensors - e.name)) else no("这个传感器没有断开")
        Event.GateLost -> if (active && !gateLost) Step.Ok(copy(gateLost = true)) else no("没在记录或已经断开")
        Event.GateBack -> if (gateLost) Step.Ok(copy(gateLost = false)) else no("仪表没有断开")
    }

    private fun no(why: String) = Step.Rejected(why)
}
