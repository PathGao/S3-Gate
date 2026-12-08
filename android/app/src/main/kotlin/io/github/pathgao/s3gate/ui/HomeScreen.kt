package io.github.pathgao.s3gate.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.sp
import io.github.pathgao.s3gate.gate.DialInfo
import io.github.pathgao.s3gate.ui.components.ActionButton
import io.github.pathgao.s3gate.ui.components.ButtonKind
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.pathgao.s3gate.core.gate.link.GateState
import io.github.pathgao.s3gate.core.gate.link.Phase
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.gate.DialCatalog
import io.github.pathgao.s3gate.gate.GateHub
import io.github.pathgao.s3gate.ui.components.Banner
import io.github.pathgao.s3gate.ui.components.BannerAction
import io.github.pathgao.s3gate.ui.components.BannerKind
import io.github.pathgao.s3gate.ui.components.Choice
import io.github.pathgao.s3gate.ui.components.Note
import io.github.pathgao.s3gate.ui.components.ProgressRing
import io.github.pathgao.s3gate.ui.components.SectionCard
import io.github.pathgao.s3gate.ui.components.SegmentedChoice
import io.github.pathgao.s3gate.ui.components.Stat
import io.github.pathgao.s3gate.ui.components.StatusBadge
import io.github.pathgao.s3gate.ui.components.TileGrid
import io.github.pathgao.s3gate.ui.components.TileSize
import io.github.pathgao.s3gate.ui.components.Tone
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * 「机车 / 骑行 / 驾驶」标签（设计文档 3.1 首页、S4，android/DESIGN.md「首页」）。
 * 主角是仪表本身：圆形表盘预览外圈一道连接环。下面是车型、一个主按钮（没连：连接仪表；连上：开始记录）和一个次按钮。
 * 实时数据随后；自行车的骑行模型收在可展开的卡片里。
 */
@Composable
fun HomeScreen(nav: Nav) {
    val g by GateHub.state.collectAsStateWithLifecycle()
    val bound by GateHub.bound.collectAsStateWithLifecycle()
    val fake by GateHub.fake.collectAsStateWithLifecycle()
    val n by io.github.pathgao.s3gate.phone.PhoneHub.nav.collectAsStateWithLifecycle()
    TabPage(Tab.RIDE.label(g.pendingMode ?: g.mode)) {
        // 上次闪退：只在首页一行（V14）
        CrashHomeBanner(nav)
        // 导航中首页最上面一张卡，按钮改「回到导航」（V6）
        if (n.engine != null) NavHomeCard(n) { backToNav(nav, n) }
        val navLabel = if (n.engine != null) "回到导航" else "开始导航"
        val navGo = { if (n.engine != null) backToNav(nav, n) else nav.go(Tab.ROUTES) }
        if (bound == null && !fake) {
            NoGateHero()
            RecordEntry(nav, ButtonKind.OUTLINE)
            ActionButton(navLabel, navGo, Modifier.fillMaxWidth(), icon = OrIcons.Navigation, kind = ButtonKind.OUTLINE)
        } else {
            GateHero(g)
            when (g.phase) {
                Phase.IDLE -> Banner("没连上仪表。仪表开机、靠近手机后会自动连上", BannerKind.INFO) { BannerAction("查看仪表") { nav.go(Tab.DEVICE) } }
                Phase.LEGACY -> Banner("仪表固件太旧，只能对时，不能从手机切车型。请升级固件", BannerKind.WARN)
                else -> {}
            }
            ModeSwitch(g)
            RecordEntry(nav)
            ActionButton(navLabel, navGo, Modifier.fillMaxWidth(), icon = OrIcons.Navigation, kind = ButtonKind.OUTLINE)
        }
        RideCard(nav, g)
        if (g.mode == Mode.BIKE) CoachCard(nav, g)
    }
}

/** 回到导航：有地图页的进地图页，演示路线和失败态回路线页的导航卡片 */
private fun backToNav(nav: Nav, n: io.github.pathgao.s3gate.phone.NavUi) {
    nav.go(Tab.ROUTES)
    if (n.fail == null && io.github.pathgao.s3gate.phone.PhoneHub.mapEngine(n.engine)) nav.open(Page.NavMap)
}

/** 首页的导航卡（V6）：「正在导航到 B」+「右转 629 m」，整行点进导航 */
@Composable
private fun NavHomeCard(n: io.github.pathgao.s3gate.phone.NavUi, onClick: () -> Unit) {
    val v = n.view
    val title = when {
        n.fail != null -> "导航没开始：${n.fail.title}"
        v.cruising || n.engine == io.github.pathgao.s3gate.phone.PhoneHub.ENGINE_CRUISE -> "巡航中"
        v.arrived -> "已到达${n.dest?.let { " $it" } ?: ""}"
        else -> "正在导航到 ${n.dest ?: "--"}"
    }
    val sub = when {
        n.fail != null -> "点这里看原因、重试"
        v.active && !v.arrived -> "${dirText(v.dir)} ${distText(v.distM)}${v.road?.let { " · $it" } ?: ""}"
        v.cruising -> "前方电子眼和限速照样发给仪表"
        else -> "算路中…"
    }
    io.github.pathgao.s3gate.ui.components.SectionCard(null) {
        io.github.pathgao.s3gate.ui.components.ListRow(title, subtitle = sub, onClick = onClick, leading = {
            Box(Modifier.size(Dims.iconBox), Alignment.Center) {
                if (n.fail != null) Icon(OrIcons.Error, null, Modifier.size(28.dp), tint = or.err) else TurnArrow(if (v.active) v.dir else null, 36.dp)
            }
        })
    }
}

/** 首页主角：圆形表盘 + 连接环，下面名字和一行状态（表盘、电量、对时） */
@OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)
@Composable
private fun GateHero(g: GateState) {
    val bound by GateHub.bound.collectAsStateWithLifecycle()
    val m = g.mode
    val dial = if (m != null) g.dials?.getOrNull(m.ordinal) else null
    val info = if (m != null && dial != null) DialCatalog.find(m, dial) else null
    Column(Modifier.fillMaxWidth().padding(top = 4.dp), horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(10.dp)) {
        StatusDial(g, info, 196.dp)
        Text(g.deviceName ?: bound?.name ?: bound?.address ?: "--", style = MaterialTheme.typography.titleMedium, color = or.ink)
        // 窄屏或大字时状态一行放不下：换行居中，不挤掉
        androidx.compose.foundation.layout.FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp, Alignment.CenterHorizontally),
            verticalArrangement = Arrangement.spacedBy(6.dp)) {
            LinkBadge(g)
            val up = g.connected
            val code = info?.code ?: dial?.let { "${it + 1}" }
            Text(listOf(
                "表盘 ${code?.takeIf { up } ?: "--"}",
                "电量 ${g.battery?.percent?.takeIf { up }?.let { "$it%" } ?: "--"}",
                "对时 ${g.clockSentUtcMs?.takeIf { up }?.let { hhmm(it) } ?: "--"}",
            ).joinToString(" · "), fontSize = 13.sp, color = or.ink2)
        }
    }
}

/** 没关联过仪表：空的圆 + 一句话 + 主按钮「找仪表」（就地弹系统选择框） */
@Composable
private fun NoGateHero() {
    val f = rememberGateFinder()
    Column(Modifier.fillMaxWidth().padding(top = 4.dp), horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(12.dp)) {
        StatusDial(null, null, 196.dp)
        Text(when (f.step) {
            FindStep.SEARCHING -> "正在找仪表…"
            FindStep.FAILED -> "没找到仪表"
            FindStep.NO_PERMISSION -> "需要「附近的设备」权限"
            else -> "还没有连仪表"
        }, style = MaterialTheme.typography.titleLarge, color = or.ink)
        Text(when (f.step) {
            FindStep.SEARCHING -> "在系统弹框里选你的仪表"
            FindStep.FAILED -> f.why ?: "--"
            FindStep.NO_PERMISSION -> "没有这个权限，手机连不上仪表"
            else -> "仪表开机，放在手机旁边。连上后导航、来电和时间都会推到仪表上"
        }, Modifier.padding(horizontal = 12.dp), style = MaterialTheme.typography.bodyMedium, color = or.ink2, textAlign = TextAlign.Center)
        FindGateButton(f, Modifier.padding(top = 4.dp))
    }
}

/**
 * 圆形表盘预览 + 外圈连接环（和仪表的圆屏、图标的圆一致）。
 * 已连：整圈浅蓝；连接中：一段浅蓝弧在转；未连：只有灰轨道；旧固件：黄环。[g] 为 null 时画空圆和仪表图标。
 */
@Composable
fun StatusDial(g: GateState?, dial: DialInfo?, size: Dp) {
    val ring = (size.value * .035f).coerceIn(3f, 7f).dp
    val gap = ring
    val track = or.surface2
    val sky = or.sky
    val warn = or.warn
    val connecting = g != null && g.phase != Phase.IDLE && g.phase != Phase.READY && g.phase != Phase.LEGACY || g?.pendingMode != null
    val spin = if (connecting) rememberInfiniteTransition(label = "ring").animateFloat(0f, 360f,
        infiniteRepeatable(tween(1200, easing = LinearEasing)), label = "spin").value else 0f
    Box(Modifier.size(size), Alignment.Center) {
        Canvas(Modifier.fillMaxSize()) {
            val w = ring.toPx()
            val inset = w / 2
            val arcSize = Size(this.size.width - w, this.size.height - w)
            // 没配对：灰色虚线环；其余：灰轨道
            if (g == null) drawArc(track, 0f, 360f, false, Offset(inset, inset), arcSize,
                style = Stroke(w, cap = StrokeCap.Round, pathEffect = androidx.compose.ui.graphics.PathEffect.dashPathEffect(floatArrayOf(w * 2.2f, w * 2.2f))))
            else drawArc(track, 0f, 360f, false, Offset(inset, inset), arcSize, style = Stroke(w))
            when {
                g == null -> {}
                g.phase == Phase.READY && g.pendingMode == null -> drawArc(sky, 0f, 360f, false, Offset(inset, inset), arcSize, style = Stroke(w))
                g.phase == Phase.LEGACY -> drawArc(warn, 0f, 360f, false, Offset(inset, inset), arcSize, style = Stroke(w))
                connecting -> drawArc(sky, spin - 90f, 90f, false, Offset(inset, inset), arcSize, style = Stroke(w, cap = StrokeCap.Round))
            }
        }
        val inner = size - (ring + gap) * 2
        // 没配对：调暗显示一块默认表盘，让人先看到仪表长什么样
        if (g == null) Box(Modifier.size(inner).alpha(.4f)) { DialPreview(DialCatalog.of(Mode.MOTO).firstOrNull(), 0, inner) }
        else DialPreview(dial, dial?.let { g.palettes[it.mode to it.index] } ?: 0, inner)
    }
}

/**
 * 车型分段：点下去高亮立刻挪到「刚点的车型」（pendingMode），和底栏第一个标签同一个值，两处一起变。
 * 发 #SM 后等仪表回 G,M；不接受或 2 秒没回，pendingMode 清掉，两处一起退回，NoticeBar 弹仪表给的原因。等回报时不能再点
 */
@Composable
fun ModeSwitch(g: GateState, modifier: Modifier = Modifier) {
    SegmentedChoice(
        Mode.entries.map { Choice<Mode?>(it, it.label, ModeIcons.of(it)) }, g.pendingMode ?: g.mode, modifier,
        enabled = g.phase == Phase.READY && g.pendingMode == null,
    ) { it?.let(GateHub::requestMode) }
}

/** 连接点：已连 / 切换中 / 连接中 / 未连接 / 旧固件 */
@Composable
fun LinkBadge(g: GateState) {
    when {
        g.pendingMode != null -> Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            ProgressRing(null, size = 18.dp, stroke = 2.dp)
            StatusBadge("切换中", Tone.NEUTRAL, dot = false)
        }
        g.phase == Phase.READY -> StatusBadge("已连接", Tone.INFO)
        g.phase == Phase.LEGACY -> StatusBadge("旧固件", Tone.WARN)
        g.phase == Phase.IDLE -> StatusBadge("未连接", Tone.NEUTRAL)
        else -> StatusBadge("连接中", Tone.NEUTRAL)
    }
}

fun hhmm(utcMs: Long): String = SimpleDateFormat("HH:mm", Locale.CHINA).format(Date(utcMs))
fun hhmmss(utcMs: Long): String = SimpleDateFormat("HH:mm:ss", Locale.CHINA).format(Date(utcMs))
