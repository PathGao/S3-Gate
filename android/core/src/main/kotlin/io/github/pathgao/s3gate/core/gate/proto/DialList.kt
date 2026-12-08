package io.github.pathgao.s3gate.core.gate.proto

/**
 * 仪表上显示哪些表盘、按什么顺序（设计文档 6.3 `#SL`，能力位 18；运行逻辑 docs/operation-logic.md 3.6）。
 * [items] 是固件 registry.c 的序号（= `#SD` 的序号），按显示顺序，主表盘和侧页都可能有。
 * [custom] false = 仪表在用默认列表（用户没定过：正式表盘全显示，Beta 不显示）
 */
data class DialList(val custom: Boolean, val items: List<Int>)

/** `#SL` / `#SL?` 编码、`G,DL` 的十六进制 */
object DialListCodec {
    /** 一条最多几个（固件 S3_DL_CHUNK） */
    const val CHUNK = 32
    /** 一个模式最多几个（固件 S3_DL_MAX） */
    const val MAX = 128
    /** `#SL?`：回三个模式的 G,DL，最后 G,DLE */
    const val QUERY = "#SL?"

    /** 整份列表切成 `#SL,模式,总数,起点,十六进制`；空列表 = `#SL,模式,0`（恢复默认） */
    fun encode(m: Mode, items: List<Int>): List<String> {
        require(items.size <= MAX && items.all { it in 0..255 }) { "表盘列表不对：$items" }
        if (items.isEmpty()) return listOf("#SL,${m.code},0")
        return items.chunked(CHUNK).mapIndexed { i, c -> "#SL,${m.code},${items.size},${i * CHUNK},${hex(c)}" }
    }

    fun hex(items: List<Int>) = items.joinToString("") { "%02x".format(it) }

    fun unhex(s: String): List<Int> {
        require(s.length % 2 == 0)
        return s.chunked(2).map { it.toInt(16) }
    }
}

/** 拼 `G,DL` 分片：每个模式一份，从起点 0 开始、接得上才拼，齐了返回整份 */
class DialListRx {
    private val got = mutableMapOf<Mode, MutableList<Int>>()

    fun feed(p: GateIn.DialListPart): DialList? {
        val cur = if (p.off == 0) mutableListOf<Int>().also { got[p.mode] = it } else got[p.mode]
        if (cur == null || cur.size != p.off) { got.remove(p.mode); return null }
        cur += p.items
        if (cur.size < p.total) return null
        got.remove(p.mode)
        return DialList(p.custom, cur.toList())
    }

    fun clear() = got.clear()
}

/**
 * 表盘管理页的编辑状态（纯逻辑，界面在 app 的 DialManageScreen）。[all] 是这个模式能放进列表的表盘（主表盘和侧页，按编号）；
 * [shown] 是要在仪表上显示的，按顺序。至少要留一个主表盘：仪表的选择页只放主表盘。
 */
data class DialListEdit(val all: List<Entry>, val shown: List<Int>) {
    /** 一个表盘：序号、是不是主表盘（侧页不进仪表的选择页，只在左右滑里）、是不是 Beta（还缺数据） */
    data class Entry(val index: Int, val main: Boolean, val beta: Boolean)

    private val byIndex = all.associateBy { it.index }
    private val mainsShown get() = shown.count { byIndex[it]?.main == true }

    /** 没显示的正式表盘、没显示的 Beta 表盘（按 [all] 的顺序） */
    val hiddenRegular get() = all.filter { it.index !in shown && !it.beta }
    val hiddenBeta get() = all.filter { it.index !in shown && it.beta }

    /** 能不能取消：最后一个主表盘不能取消 */
    fun canHide(index: Int) = index in shown && (byIndex[index]?.main != true || mainsShown > 1)

    /** 勾上加到最后；取消就拿掉（最后一个主表盘拿不掉，原样返回） */
    fun toggle(index: Int): DialListEdit = when {
        index in shown -> if (canHide(index)) copy(shown = shown - index) else this
        byIndex.containsKey(index) -> copy(shown = shown + index)
        else -> this
    }

    /** 拖动：把第 [from] 个挪到第 [to] 个 */
    fun move(from: Int, to: Int): DialListEdit {
        if (from !in shown.indices || to !in shown.indices || from == to) return this
        val l = shown.toMutableList()
        l.add(to, l.removeAt(from))
        return copy(shown = l)
    }

    /**
     * 存到仪表后当前表盘会变成哪个：[current] 还在列表里（主表盘）就不变，否则是列表里第一个主表盘（固件 dlist_keep）。
     * 返回 null = 不变
     */
    fun replacementFor(current: Int?): Int? {
        if (current != null && current in shown && byIndex[current]?.main == true) return null
        return shown.firstOrNull { byIndex[it]?.main == true }
    }

    companion object {
        /** 从仪表回报的列表开始编辑：不认识的序号丢掉（App 打包的清单比固件旧时） */
        fun of(all: List<Entry>, device: DialList): DialListEdit {
            val known = all.map { it.index }.toSet()
            return DialListEdit(all, device.items.filter { it in known }.distinct())
        }
    }
}
