package io.github.pathgao.s3gate.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.route.RoutePlan
import io.github.pathgao.s3gate.nav.Amap
import io.github.pathgao.s3gate.nav.RoutePlanHub
import io.github.pathgao.s3gate.phone.PhoneHub
import io.github.pathgao.s3gate.ui.components.ActionButton
import io.github.pathgao.s3gate.ui.components.Banner
import io.github.pathgao.s3gate.ui.components.BusyLine
import io.github.pathgao.s3gate.ui.components.ErrorBox
import io.github.pathgao.s3gate.ui.components.BannerKind
import io.github.pathgao.s3gate.ui.components.ButtonKind
import io.github.pathgao.s3gate.ui.components.ButtonSize
import io.github.pathgao.s3gate.ui.components.Choice
import io.github.pathgao.s3gate.ui.components.IconAction
import io.github.pathgao.s3gate.ui.components.ListRow
import io.github.pathgao.s3gate.ui.components.Note
import io.github.pathgao.s3gate.ui.components.SectionCard
import io.github.pathgao.s3gate.ui.components.SegmentedChoice
import io.github.pathgao.s3gate.ui.components.StatusBadge
import io.github.pathgao.s3gate.ui.components.Tone

/**
 * 选路页（G7，oil-ui 评审 V7 V9 V16）：车型、起终点、最多 3 个途经点、「不走高速」（摩托默认开）。
 * 终点、途经点、车型、高速开关一变就自动算（没有「算路线」按钮），最多 3 条对比，结果紧跟在路线卡下面；
 * 选好终点后搜索收成一行；「开始导航」「模拟」固定在页面底部。
 * 从地图分享进来（G16）时预填起终点和途经点，顶上说明导入了什么、为什么没有原路线。
 */
@Composable
fun RoutePlanScreen(nav: Nav) {
    val u by RoutePlanHub.ui.collectAsStateWithLifecycle()
    val n by PhoneHub.nav.collectAsStateWithLifecycle()
    var q by rememberSaveable { mutableStateOf("") }
    // 搜索区：还没终点时展开；选了终点或途经点后收成一行
    var searching by rememberSaveable { mutableStateOf(u.dest == null) }
    LaunchedEffect(u.searchHint) { u.searchHint?.let { q = it; searching = true } }
    val canGo = u.chosen != null && !u.busy && n.engine == null
    SubPage("选路", nav::back, bottom = if (u.dest == null) null else ({
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            ActionButton("开始导航", { RoutePlanHub.go(false); nav.back() }, Modifier.weight(1f), icon = OrIcons.Navigation, enabled = canGo, size = ButtonSize.LARGE)
            ActionButton("模拟", { RoutePlanHub.go(true); nav.back() }, Modifier.weight(.6f), icon = OrIcons.Play, kind = ButtonKind.OUTLINE, enabled = canGo, size = ButtonSize.LARGE)
        }
    })) {
        u.share?.let { s ->
            Banner(s.state, if (s.state.startsWith("没")) BannerKind.WARN else BannerKind.INFO)
            s.note?.let { Note(it) }
        }
        if (n.engine != null) Banner("正在导航：结束当前导航后才能选路", BannerKind.WARN)

        SectionCard("路线") {
            // 车型：顺序、图标和首页一样（摩托 / 自行车 / 汽车，V16）
            SegmentedChoice(Mode.entries.map { Choice(it, it.label, ModeIcons.of(it)) }, u.mode, Modifier.fillMaxWidth().padding(top = 8.dp, bottom = 4.dp),
                enabled = !u.busy) { RoutePlanHub.setMode(it) }
            ListRow(u.from?.name ?: "当前位置", icon = OrIcons.Origin, subtitle = "起点", chevron = false) {
                if (u.from != null) IconAction(OrIcons.Close, "改从当前位置出发", { RoutePlanHub.clearFrom() })
            }
            u.vias.forEachIndexed { i, v ->
                ListRow(v.name, icon = OrIcons.AddWaypoint, subtitle = "途经点 ${i + 1}", chevron = false) {
                    IconAction(OrIcons.Close, "去掉途经点 ${i + 1}", { RoutePlanHub.removeVia(i) })
                }
            }
            ListRow(u.dest?.name ?: "还没选终点", icon = OrIcons.Flag, subtitle = u.destAddr ?: "终点", chevron = false)
            if (RoutePlan.hasHighwaySwitch(u.mode)) ListRow("不走高速", icon = OrIcons.Route,
                subtitle = if (u.mode == Mode.MOTO) "摩托默认打开：多数高速禁止摩托车" else "汽车默认关闭", chevron = false) {
                Switch(u.noHighway, { RoutePlanHub.setNoHighway(it) }, enabled = !u.busy)
            }
        }

        // 结果紧跟路线卡：算路中 / 失败（一句人话 + 一个按钮，V4）/ 几条路线
        when {
            u.busy -> SectionCard(null) { BusyLine("正在算路线…") }
            u.fail != null -> ErrorBox(u.fail!!, { RoutePlanHub.fix(u.fail!!.fix) })
            u.options.isNotEmpty() -> SectionCard("选一条") {
                u.options.forEach { o ->
                    val m = u.share?.match?.get(o.id)
                    ListRow(o.label ?: "路线", subtitle = RoutePlan.summary(o) + (m?.let { "\n和分享路线吻合 $it%" } ?: ""), chevron = false,
                        leading = { RadioButton(u.chosen == o.id, { RoutePlanHub.choose(o.id) }) }, onClick = { RoutePlanHub.choose(o.id) }) {
                        if (o.tollYuan > 0) StatusBadge("收费", Tone.WARN)
                    }
                }
            }
        }
        u.error?.let { Note(it, icon = OrIcons.Warning, color = or.warnText) }

        if (!searching) SectionCard(null) {
            ListRow("改终点或加途经点", icon = OrIcons.Search, onClick = { searching = true })
        } else SectionCard("搜地点") {
            OutlinedTextField(q, { q = it }, Modifier.fillMaxWidth(), singleLine = true, label = { Text("终点或途经点") },
                trailingIcon = {
                    if (n.searching) io.github.pathgao.s3gate.ui.components.ProgressRing(null, size = 22.dp, stroke = 2.dp)
                    else androidx.compose.material3.IconButton({ PhoneHub.search(q) }, enabled = q.isNotBlank() && Amap.hasKey) {
                        androidx.compose.material3.Icon(OrIcons.Search, "搜索")
                    }
                },
                keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search), keyboardActions = KeyboardActions(onSearch = { PhoneHub.search(q) }))
            // 整行点 = 设为终点；行尾一个图标按钮加为途经点（V9）
            SearchResults(n, max = 6, trailing = { p ->
                IconAction(OrIcons.AddWaypoint, "加为途经点", { RoutePlanHub.addVia(p); searching = false }, enabled = u.vias.size < RoutePlan.MAX_VIAS)
            }) { p -> RoutePlanHub.setDest(p); searching = false }
        }

        if (u.recents.isNotEmpty() && (searching || u.dest == null)) SectionCard("最近去过") {
            u.recents.forEach { r ->
                ListRow(r.name, icon = OrIcons.Flag, subtitle = placeLine(RoutePlanHub.away(r.lat, r.lon), r.address), chevron = false,
                    onClick = { RoutePlanHub.setDest(r); searching = false })
            }
        }
    }
}
