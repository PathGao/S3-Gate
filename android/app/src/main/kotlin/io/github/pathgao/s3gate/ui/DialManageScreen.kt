package io.github.pathgao.s3gate.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyListScope
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.zIndex
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.pathgao.s3gate.core.gate.link.Phase
import io.github.pathgao.s3gate.core.gate.proto.Caps
import io.github.pathgao.s3gate.core.gate.proto.DialListEdit
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.gate.DialCatalog
import io.github.pathgao.s3gate.gate.DialInfo
import io.github.pathgao.s3gate.gate.GateHub
import io.github.pathgao.s3gate.ui.components.ActionButton
import io.github.pathgao.s3gate.ui.components.Banner
import io.github.pathgao.s3gate.ui.components.BannerAction
import io.github.pathgao.s3gate.ui.components.BannerKind
import io.github.pathgao.s3gate.ui.components.ButtonKind
import io.github.pathgao.s3gate.ui.components.Choice
import io.github.pathgao.s3gate.ui.components.Note
import io.github.pathgao.s3gate.ui.components.ProgressRing
import io.github.pathgao.s3gate.ui.components.SegmentedChoice
import io.github.pathgao.s3gate.ui.components.StatusBadge
import io.github.pathgao.s3gate.ui.components.Tone

/** 表盘管理的一行高 64：拖动时按它算挪了几格 */
private val ROW = 64.dp

/**
 * 表盘管理（设计文档 S5「表盘管理」，协议 6.3 `#SL`）：每个模式一份列表，勾上的按顺序出现在仪表上（选择页和左右滑），
 * 按住右边的把手拖动排序；没勾的正式表盘按类列在下面，Beta（还缺数据）单独一组，每个写缺什么。
 * 改动先在手机上攒着，点「保存到仪表」一次发出去，显示的列表只认仪表回报（G,DL）。至少留一个主表盘。
 */
@Composable
fun DialManageScreen(nav: Nav) {
    val g by GateHub.state.collectAsStateWithLifecycle()
    var mode by remember { mutableStateOf(g.mode ?: Mode.MOTO) }
    val locked = when {
        g.phase == Phase.LEGACY -> "仪表固件不认识 App 的扩展命令，不能从手机管理表盘。请升级固件"
        g.phase != Phase.READY -> "连上仪表才能管理表盘"
        g.hello?.has(Caps.DIAL_LIST) != true -> "这台仪表的固件还不支持从手机管理表盘，请升级固件"
        else -> null
    }
    val infos = remember(mode) { DialCatalog.listable(mode) }
    val byIndex = remember(infos) { infos.associateBy { it.index } }
    val entries = remember(infos) { infos.map { DialListEdit.Entry(it.index, !it.side, it.beta) } }
    val device = g.dialLists[mode]
    // 仪表还没回报（没连上、旧固件）：按 App 打包的清单显示默认列表，只能看
    val base = remember(entries, device) {
        device?.let { DialListEdit.of(entries, it) } ?: DialListEdit(entries, entries.filter { !it.beta }.map { it.index })
    }
    var edit by remember(base) { mutableStateOf(base) }
    val pending = g.pendingDialList != null
    val canEdit = locked == null && device != null && !pending
    val dirty = edit.shown != base.shown
    val current = g.dials?.getOrNull(mode.ordinal)

    Column(Modifier.fillMaxSize().background(or.bg)) {
        Header("表盘管理", nav::back)
        val list = rememberLazyListState()
        val density = LocalDensity.current
        val rowPx = with(density) { ROW.toPx() }
        var dragging by remember { mutableStateOf<Int?>(null) }
        var dragY by remember { mutableFloatStateOf(0f) }

        LazyColumn(Modifier.weight(1f).fillMaxWidth(), state = list,
            contentPadding = androidx.compose.foundation.layout.PaddingValues(start = Dims.page, end = Dims.page, top = 8.dp, bottom = 16.dp)) {
            item("mode") {
                Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                    SegmentedChoice(Mode.entries.map { Choice(it, it.label, ModeIcons.of(it)) }, mode) { mode = it }
                    locked?.let { Banner(it, BannerKind.INFO) { if (g.phase != Phase.READY && g.phase != Phase.LEGACY) BannerAction("查看仪表") { nav.go(Tab.DEVICE) } } }
                    if (locked == null && device == null) Note("正在读仪表上的列表…")
                    Note("勾上的表盘按这个顺序出现在仪表上：表盘选择页和左右滑都只有它们。按住右边的把手拖动排序")
                }
            }
            // 当前表盘被取消：说清楚保存后仪表换成哪个
            val repl = edit.replacementFor(current)
            if (current != null && repl != null && byIndex[current] != null) item("repl") {
                Banner("正在用的 ${short(byIndex[current]!!)} 没勾上，保存后仪表换成 ${byIndex[repl]?.let(::short) ?: "--"}（列表里第一个）",
                    BannerKind.WARN, Modifier.padding(top = 12.dp))
            }

            label("shownLabel", "在仪表上显示 · ${edit.shown.size} 个")
            edit.shown.forEachIndexed { pos, idx ->
                val d = byIndex[idx] ?: return@forEachIndexed
                item("s$idx") {
                    val me = dragging == idx
                    DialRow(d, checked = true, enabled = canEdit && edit.canHide(idx), current = idx == current,
                        shape = cardShape(pos == 0, pos == edit.shown.lastIndex), divider = pos < edit.shown.lastIndex,
                        modifier = Modifier.zIndex(if (me) 1f else 0f).graphicsLayer { translationY = if (me) dragY else 0f; shadowElevation = if (me) 12f else 0f },
                        onToggle = { edit = edit.toggle(idx) },
                        handle = Modifier.pointerInput(idx, canEdit) {
                            if (!canEdit) return@pointerInput
                            detectDragGestures(
                                onDragStart = { dragging = idx; dragY = 0f },
                                onDragEnd = { dragging = null; dragY = 0f },
                                onDragCancel = { dragging = null; dragY = 0f },
                            ) { change, amount ->
                                change.consume()
                                dragY += amount.y
                                // 拖到屏幕上下边：列表跟着滚，行留在手指下
                                val info = list.layoutInfo
                                val it = info.visibleItemsInfo.firstOrNull { v -> v.key == "s$idx" }
                                if (it != null) {
                                    val y = it.offset + dragY
                                    val edge = when {
                                        y < info.viewportStartOffset + rowPx * .5f -> -rowPx / 6
                                        y + rowPx > info.viewportEndOffset - rowPx * .5f -> rowPx / 6
                                        else -> 0f
                                    }
                                    if (edge != 0f) dragY += list.dispatchRawDelta(edge)
                                }
                                val at = edit.shown.indexOf(idx)
                                if (dragY > rowPx / 2 && at < edit.shown.lastIndex) { edit = edit.move(at, at + 1); dragY -= rowPx }
                                else if (dragY < -rowPx / 2 && at > 0) { edit = edit.move(at, at - 1); dragY += rowPx }
                            }
                        })
                }
            }

            val hidden = edit.hiddenRegular
            if (hidden.isNotEmpty()) {
                label("hiddenLabel", "没显示的表盘 · ${hidden.size} 个（点一下加到最后）")
                hidden.groupBy { byIndex[it.index]?.group ?: if (!it.main) "侧页" else "其他" }.forEach { (grp, es) ->
                    item("g$grp") { Text(grp, Modifier.padding(start = 4.dp, top = 8.dp, bottom = 4.dp), fontSize = 12.sp, color = or.ink2) }
                    es.forEachIndexed { i, e ->
                        val d = byIndex[e.index] ?: return@forEachIndexed
                        item("h${e.index}") {
                            DialRow(d, checked = false, enabled = canEdit, current = e.index == current, shape = cardShape(i == 0, i == es.lastIndex),
                                divider = i < es.lastIndex, onToggle = { edit = edit.toggle(e.index) })
                        }
                    }
                }
            }

            val beta = edit.hiddenBeta
            if (beta.isNotEmpty()) {
                label("betaLabel", "Beta · 还缺数据 · ${beta.size} 个")
                item("betaNote") { Note("表盘上有项目现在没有数据来源，缺的地方显示「--」。勾上也能在仪表上显示") }
                beta.forEachIndexed { i, e ->
                    val d = byIndex[e.index] ?: return@forEachIndexed
                    item("b${e.index}") {
                        DialRow(d, checked = false, enabled = canEdit, current = e.index == current, shape = cardShape(i == 0, i == beta.lastIndex),
                            divider = i < beta.lastIndex, onToggle = { edit = edit.toggle(e.index) })
                    }
                }
            }
        }

        // 底部：恢复默认（描边）+ 保存到仪表（这一屏唯一的实心按钮）
        Column(Modifier.fillMaxWidth().background(or.bg).navigationBarsPadding()) {
            HorizontalDivider(color = or.line)
            Row(Modifier.fillMaxWidth().padding(horizontal = Dims.page, vertical = 10.dp), horizontalArrangement = Arrangement.spacedBy(12.dp),
                verticalAlignment = Alignment.CenterVertically) {
                ActionButton(if (dirty) "撤销改动" else "恢复默认", {
                    if (dirty) edit = base else GateHub.requestDialList(mode, emptyList())
                }, Modifier.weight(1f), kind = ButtonKind.OUTLINE, enabled = canEdit && (dirty || device?.custom == true))
                Box(Modifier.weight(1f), Alignment.Center) {
                    ActionButton("保存到仪表", { GateHub.requestDialList(mode, edit.shown) }, Modifier.fillMaxWidth(), enabled = canEdit && dirty)
                    if (pending) ProgressRing(null, size = 24.dp, stroke = 3.dp, color = or.blue)
                }
            }
        }
    }
}

private fun short(d: DialInfo) = d.code ?: d.name

private fun LazyListScope.label(key: String, text: String) = item(key) {
    Text(text, Modifier.padding(start = 4.dp, top = 20.dp, bottom = 6.dp), style = MaterialTheme.typography.labelMedium, color = or.ink2,
        fontWeight = FontWeight.SemiBold)
}

/** 一组连续的行拼成一张卡片：第一行上面圆角、最后一行下面圆角 */
private fun cardShape(first: Boolean, last: Boolean): Shape {
    val r = 16.dp
    return RoundedCornerShape(if (first) r else 0.dp, if (first) r else 0.dp, if (last) r else 0.dp, if (last) r else 0.dp)
}

/**
 * 一行：勾选圈、缩略图、编号和名字、下面一行（类 / 侧页 / Beta 缺什么）、正在用的标记、拖动把手（只在已勾的行）。
 * 点勾选圈或整行切换勾选；最后一个主表盘的勾是灰的
 */
@Composable
private fun DialRow(d: DialInfo, checked: Boolean, enabled: Boolean, current: Boolean, shape: Shape, divider: Boolean, onToggle: () -> Unit,
                    modifier: Modifier = Modifier, handle: Modifier? = null) {
    Column(modifier.fillMaxWidth().clip(shape).background(or.block)) {
        Row(Modifier.fillMaxWidth().height(ROW - if (divider) 1.dp else 0.dp).clickable(enabled = enabled, onClick = onToggle)
            .padding(start = 4.dp, end = if (handle != null) 0.dp else 12.dp), verticalAlignment = Alignment.CenterVertically) {
            Box(Modifier.size(Dims.touch), Alignment.Center) {
                val on = checked
                Box(Modifier.size(24.dp).clip(CircleShape).background(if (on) (if (enabled) or.brand else or.surface2) else or.block)
                    .then(if (on) Modifier else Modifier.border(2.dp, or.outline, CircleShape)), Alignment.Center) {
                    if (on) Icon(OrIcons.Check, if (on) "已勾选" else "没勾选", Modifier.size(16.dp), tint = if (enabled) or.onBrand else or.ink2)
                }
            }
            DialPreview(d, 0, 44.dp)
            Column(Modifier.weight(1f).padding(start = 12.dp), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(dialLabel(d), fontSize = 15.sp, color = or.ink, fontWeight = if (current) FontWeight.Bold else FontWeight.Medium,
                    maxLines = 1, overflow = TextOverflow.Ellipsis)
                val sub = when {
                    d.beta -> "缺：${d.betaWhy ?: "--"}"
                    d.side -> "侧页：只在左右滑里，不进选择页"
                    else -> d.group ?: ""
                }
                if (sub.isNotEmpty()) Text(sub, fontSize = 12.sp, color = if (d.beta) or.warnText else or.ink2, maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
            if (current) StatusBadge("正在用", Tone.INFO, Modifier.padding(start = 6.dp))
            else if (d.beta && checked) StatusBadge("Beta", Tone.WARN, Modifier.padding(start = 6.dp))
            // 把手上的点按吃掉，免得点把手变成取消勾选
            if (handle != null) Box(Modifier.size(Dims.touch).then(handle).pointerInput(Unit) { detectTapGestures { } }, Alignment.Center) {
                Icon(OrIcons.DragHandle, "拖动排序", Modifier.size(22.dp), tint = if (enabled || checked) or.ink2 else or.outline)
            }
        }
        if (divider) HorizontalDivider(Modifier.padding(start = 64.dp), color = or.line)
    }
}
