package io.github.pathgao.s3gate.core.nav

/**
 * 模拟导航车速（oil-ui 评审 V10、V12）：演示路线和地图模拟用同一组档位，地图页一个按钮按顺序循环。
 */
object SimSpeed {
    val STEPS = listOf(20, 40, 60, 100)
    /** 两种模拟起步都是 40 km/h */
    const val START = 40

    /** 下一档：100 之后回到 20；不在档位里的值（旧版本留下的 36 等）跳到比它大的第一档 */
    fun next(kmh: Int): Int = STEPS.firstOrNull { it > kmh } ?: STEPS.first()
}

/**
 * 全屏地图页上的仪表连接小条（V13）：已连时不显示；断开显示「仪表已断开 · 正在重连」；
 * 重连上后显示 [OK_MS] 毫秒「已重连」再消失。没配对过仪表时什么都不显示（没有可重连的东西）。
 */
class LinkChip {
    enum class Show(val text: String) { LOST("仪表已断开 · 正在重连"), BACK("已重连") }

    private var wasConnected: Boolean? = null
    private var backAt = 0L

    /** 每次连接状态或时间变了调：[paired] 有没有配对过仪表，[connected] 现在连没连上 */
    fun on(paired: Boolean, connected: Boolean, now: Long): Show? {
        val prev = wasConnected
        wasConnected = connected
        if (!paired) return null
        if (!connected) return Show.LOST
        if (prev == false) backAt = now
        return if (backAt != 0L && now - backAt < OK_MS) Show.BACK else null
    }

    companion object { const val OK_MS = 2_000L }
}
