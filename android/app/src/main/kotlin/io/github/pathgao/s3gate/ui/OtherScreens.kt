package io.github.pathgao.s3gate.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.pathgao.s3gate.BuildConfig
import io.github.pathgao.s3gate.core.gate.link.Phase
import io.github.pathgao.s3gate.core.gate.proto.Caps
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.gate.DebugGate
import io.github.pathgao.s3gate.gate.GateHub
import io.github.pathgao.s3gate.ui.components.ActionButton
import io.github.pathgao.s3gate.ui.components.ButtonKind
import io.github.pathgao.s3gate.ui.components.EmptyState
import io.github.pathgao.s3gate.ui.components.ListRow
import io.github.pathgao.s3gate.ui.components.Note
import io.github.pathgao.s3gate.ui.components.ProgressRing
import io.github.pathgao.s3gate.ui.components.RowValue
import io.github.pathgao.s3gate.ui.components.SectionCard
import io.github.pathgao.s3gate.ui.components.StatusBadge
import io.github.pathgao.s3gate.ui.components.Tone

/** S3 首次设置：对时结果 + 选模式（仪表同步切）+ 完成 */
@Composable
fun SetupScreen(nav: Nav) {
    val g by GateHub.state.collectAsStateWithLifecycle()
    SubPage("首次设置", nav::back) {
        SectionCard("对时") {
            ListRow(if (g.clockSentUtcMs != null) "已把手机时间发给仪表" else "还没对时", icon = OrIcons.Schedule,
                subtitle = "仪表上的时钟应该和手机一致") { RowValue(g.clockSentUtcMs?.let(::hhmmss) ?: "--") }
        }
        SectionCard("这台仪表主要用在") {
            Mode.entries.forEach { m ->
                val on = g.mode == m
                ListRow(m.label, icon = ModeIcons.of(m), iconTint = if (on) or.blue else or.ink, chevron = false,
                    enabled = g.phase == Phase.READY && g.pendingMode == null, onClick = { GateHub.requestMode(m) }) {
                    when {
                        g.pendingMode == m -> ProgressRing(null, size = 22.dp, stroke = 2.dp)
                        on -> StatusBadge("当前", Tone.INFO, icon = OrIcons.Check)
                    }
                }
            }
        }
        when {
            g.phase == Phase.LEGACY -> Note("仪表固件太旧，不能从手机切模式。请在仪表菜单里切换，或升级固件")
            g.mode != null -> Note("仪表上应该显示${g.mode!!.label}模式的表盘了。也可以在仪表上长按表盘进菜单换")
        }
        ActionButton("完成", { nav.go(Tab.RIDE) }, Modifier.fillMaxWidth(), icon = OrIcons.Check, large = true)
    }
}

/** S19 关于与诊断（B1 部分）：版本、能力位、debug 包的假仪表开关 */
@Composable
fun AboutScreen(nav: Nav) {
    val g by GateHub.state.collectAsStateWithLifecycle()
    SubPage("关于与诊断", nav::back) {
        SectionCard("版本") {
            ListRow("App", icon = OrIcons.Phone) { RowValue(BuildConfig.VERSION_NAME + if (BuildConfig.DEBUG) " debug" else "") }
            ListRow("仪表固件", icon = OrIcons.Firmware) { RowValue(g.hello?.firmware ?: "--") }
            ListRow("扩展协议", icon = OrIcons.Link, subtitle = if (g.phase == Phase.LEGACY) "仪表没回 G,H：不认扩展命令" else null) {
                RowValue(g.hello?.proto?.let { "第 $it 版" } ?: "--")
            }
        }
        SectionCard("诊断") {
            val lines by GateHub.logLines.collectAsStateWithLifecycle()
            ListRow("重新看新手引导", icon = OrIcons.Help, subtitle = "权限、配对、车型、导航", onClick = { Onboarding.open() })
            ListRow("协议日志", icon = OrIcons.Code, subtitle = "手机和仪表来往的每一条，可导出给电脑上的预览工具", onClick = { nav.open(Page.ProtoLog) }) {
                RowValue("${lines.size} 条")
            }
        }
        CrashSection()
        DemoRouteCard()
        SectionCard("仪表能力") {
            val h = g.hello
            if (h == null) Note("连上支持扩展的仪表后显示")
            else Column {
                Caps.NAMES.forEach { (bit, name) ->
                    ListRow(name, chevron = false) { if (h.has(bit)) StatusBadge("有", Tone.OK) else StatusBadge("没有", Tone.NEUTRAL) }
                }
            }
        }
        if (DebugGate.available) {
            FakeSwitch()
            val fake by GateHub.fake.collectAsStateWithLifecycle()
            if (fake) SectionCard("假仪表现在显示（B5）") {
                var k by androidx.compose.runtime.remember { androidx.compose.runtime.mutableIntStateOf(0) }
                androidx.compose.runtime.LaunchedEffect(Unit) { while (true) { kotlinx.coroutines.delay(1_000); k++ } }
                androidx.compose.runtime.key(k) { DebugGate.shown().forEach { (a, b) -> ListRow(a, chevron = false) { RowValue(b) } } }
                listOf("T,A" to "来电时按住接听", "T,W" to "滑到天气页要天气", "T,M,Q" to "进音乐页", "T,M,T,0,0,1" to "音乐页点播放暂停").forEach { (t, what) ->
                    ListRow("仪表上$what", icon = OrIcons.Keys, subtitle = t, chevron = false, enabled = g.phase == Phase.READY,
                        onClick = { DebugGate.tapOnDevice(t, GateHub.dispatcher) })
                }
            }
            if (fake) SectionCard("模拟仪表上的操作") {
                Note("等于在仪表菜单里选了这个模式的第一个表盘并点中间大图：仪表推 G,M（模式变了才推）和 G,D，App 跟着变")
                Mode.entries.forEach { m ->
                    ListRow("仪表菜单里提交${m.label}", icon = ModeIcons.of(m), chevron = false, enabled = g.phase == Phase.READY,
                        onClick = { DebugGate.commitOnDevice(m, io.github.pathgao.s3gate.gate.DialCatalog.of(m).firstOrNull()?.index ?: 0, GateHub.dispatcher) })
                }
                // 等于在仪表菜单里点配色条：仪表推 G,P。当前表盘没有配色时不显示
                val cur = g.mode?.let { m -> g.dials?.getOrNull(m.ordinal)?.let { io.github.pathgao.s3gate.gate.DialCatalog.find(m, it) } }
                if (cur != null && cur.palettes >= 2) ListRow("仪表菜单里点配色条", icon = OrIcons.Layers, chevron = false, enabled = g.phase == Phase.READY,
                    subtitle = dialLabel(cur), onClick = { DebugGate.tapPaletteOnDevice(cur.mode, cur.index, GateHub.dispatcher) })
            }
        }

    }
}
