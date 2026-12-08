package io.github.pathgao.s3gate.core.state

/**
 * 界面状态机的一步（AGENTS「状态机与 UI」L2）：要么转到下一个状态，要么明确拒绝并说明为什么。
 * 拒绝时调用方保持原状态，不静默吞掉。异步结果过期（代号对不上）也走拒绝。
 */
sealed interface Step<out S> {
    data class Ok<S>(val next: S) : Step<S>
    data class Rejected(val why: String) : Step<Nothing>
}

/** 接受时取新状态，拒绝时保持 [current] */
fun <S> Step<S>.orKeep(current: S): S = if (this is Step.Ok) next else current
