package io.github.pathgao.s3gate.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.pathgao.s3gate.CrashLog
import io.github.pathgao.s3gate.core.gate.proto.MotoNav
import io.github.pathgao.s3gate.core.nav.SimSpeed
import io.github.pathgao.s3gate.nav.NavVoice
import io.github.pathgao.s3gate.phone.NavUi
import io.github.pathgao.s3gate.phone.PhoneHub
import io.github.pathgao.s3gate.ui.components.ActionButton
import io.github.pathgao.s3gate.ui.components.Banner
import io.github.pathgao.s3gate.ui.components.BannerAction
import io.github.pathgao.s3gate.ui.components.BannerKind
import io.github.pathgao.s3gate.ui.components.ButtonKind
import io.github.pathgao.s3gate.ui.components.Choice
import io.github.pathgao.s3gate.ui.components.ListRow
import io.github.pathgao.s3gate.ui.components.Note
import io.github.pathgao.s3gate.ui.components.SectionCard
import io.github.pathgao.s3gate.ui.components.SegmentedChoice
import kotlin.math.cos
import kotlin.math.sin

/** 导航页（NavNow 卡片里）：更快路线（G3）、模拟导航暂停调速（G12）、巡航说明（G6） */
@Composable
fun NavNowExtras(n: NavUi) {
    val v = n.view
    if (v.faster > 0) Banner("有更快的路线，能省约 ${v.faster} 分钟", BannerKind.INFO) {
        BannerAction("换这条", primary = true) { PhoneHub.acceptFaster() }
    }
    if (v.cruising) Note("不设目的地：前方电子眼、限速和道路安全提示照样发给仪表。连续 10 分钟没动自动退出")
    if (PhoneHub.simEngine(n.engine)) {
        ActionButton(if (n.simPaused) "继续" else "暂停", { PhoneHub.simPause(!n.simPaused) }, Modifier.fillMaxWidth(),
            icon = if (n.simPaused) OrIcons.Play else OrIcons.Pause, kind = ButtonKind.TONAL)
        // 演示路线和地图模拟同一组档位，当前值总是高亮（V12）
        ListRow("模拟车速（km/h）", icon = OrIcons.Speed, chevron = false)
        SegmentedChoice(SimSpeed.STEPS.map { Choice(it, "$it") }, n.simKmh, Modifier.fillMaxWidth()) { PhoneHub.simSpeed(it) }
    }
}

/**
 * 转向箭头（V11，和仪表上的方向一样分 7 种）：一根竖干往上，到中间按方向拐出去，末端一个箭头。到达画终点旗。
 * 自己画线条，不压字、不变形
 */
@Composable
fun TurnArrow(dir: MotoNav.Dir?, size: Dp, color: Color = or.brandText) {
    if (dir == MotoNav.Dir.A) { Icon(OrIcons.Flag, "到达", Modifier.size(size), tint = color); return }
    Canvas(Modifier.size(size)) {
        val w = this.size.width
        val st = Stroke(w * .11f, cap = StrokeCap.Round, join = StrokeJoin.Round)
        val p = Path()
        fun head(tip: Offset, dx: Float, dy: Float) {
            val l = w * .2f
            listOf(145.0, -145.0).forEach { a ->
                val r = Math.toRadians(a)
                val hx = (dx * cos(r) - dy * sin(r)).toFloat(); val hy = (dx * sin(r) + dy * cos(r)).toFloat()
                p.moveTo(tip.x, tip.y); p.lineTo(tip.x + hx * l, tip.y + hy * l)
            }
        }
        if (dir == MotoNav.Dir.U) {
            // 掉头：往上、向左折回、往下
            p.moveTo(w * .66f, w * .92f); p.lineTo(w * .66f, w * .38f)
            p.cubicTo(w * .66f, w * .08f, w * .3f, w * .08f, w * .3f, w * .38f)
            p.lineTo(w * .3f, w * .7f)
            head(Offset(w * .3f, w * .72f), 0f, 1f)
        } else {
            val deg = when (dir) { MotoNav.Dir.R -> 90.0; MotoNav.Dir.SR -> 45.0; MotoNav.Dir.L -> -90.0; MotoNav.Dir.SL -> -45.0; else -> 0.0 }
            val r = Math.toRadians(deg)
            val dx = sin(r).toFloat(); val dy = (-cos(r)).toFloat()
            val knee = Offset(w * .5f - dx * w * .1f, if (deg == 0.0) w * .5f else w * .55f)
            val len = if (deg == 0.0) w * .4f else w * .36f
            val tip = Offset(knee.x + dx * len, knee.y + dy * len)
            p.moveTo(w * .5f - dx * w * .1f, w * .92f); p.lineTo(knee.x, knee.y); p.lineTo(tip.x, tip.y)
            head(tip, dx, dy)
        }
        drawPath(p, color, style = st)
    }
}

/** 方向的文字（读屏和箭头旁的小字） */
fun dirText(d: MotoNav.Dir?) = when (d) {
    MotoNav.Dir.L -> "左转"; MotoNav.Dir.R -> "右转"; MotoNav.Dir.SL -> "左前"; MotoNav.Dir.SR -> "右前"
    MotoNav.Dir.U -> "掉头"; MotoNav.Dir.A -> "到达"; else -> "直行"
}

fun distText(m: Int) = if (m >= 1000) "%.1f km".format(m / 1000f) else "$m m"

/** 路线页：没在导航时的「巡航」入口（G6） */
@Composable
fun CruiseCard() = SectionCard("巡航") {
    ListRow("不设目的地", icon = OrIcons.Speed, subtitle = "只提醒前方电子眼、限速和急弯、学校、隧道这类安全提示。连续 10 分钟没动自动退出", chevron = false)
    ActionButton("开始巡航", { PhoneHub.startCruise() }, Modifier.fillMaxWidth(), icon = OrIcons.Play, kind = ButtonKind.TONAL)
}

/**
 * 导航设置页：仪表地图上的两个开关（G8 弯道急缓上色 `#Q`、G14 清爽模式 `#w`）。存手机，改了马上发，连上、重连时补发。
 * 仪表连着但固件不认（没报能力位 19，见 Caps.MAP_TOGGLES）时置灰、写原因；没连上时照样能改，连上再发
 */
@Composable
fun GateMapCard(g: io.github.pathgao.s3gate.core.gate.link.GateState) = SectionCard("仪表地图") {
    val p by PhoneHub.phone.collectAsStateWithLifecycle()
    val ok = !g.connected || g.has(io.github.pathgao.s3gate.core.gate.proto.Caps.MAP_TOGGLES)
    ListRow("弯道急缓上色", icon = OrIcons.Route, subtitle = "前方路线按弯急涂绿、黄、红，盖过路况色", enabled = ok, chevron = false) {
        androidx.compose.material3.Switch(p.curve && ok, PhoneHub::setCurve, enabled = ok)
    }
    ListRow("清爽模式", icon = OrIcons.Map, subtitle = "地图照画，不画电子眼、红绿灯、路况和原路线，不显示限速牌和剩余里程", enabled = ok, chevron = false) {
        androidx.compose.material3.Switch(p.clean && ok, PhoneHub::setClean, enabled = ok)
    }
    Note(when {
        !ok -> "这台仪表的固件不认这两项，请升级固件"
        !g.connected -> "存在手机上，连上仪表时发过去"
        else -> "只在仪表的地图表盘上起作用。像素风 M01 还不认清爽模式"
    }, icon = if (ok) OrIcons.Info else OrIcons.Warning, color = if (ok) or.ink2 else or.warnText)
}

/** 路线页那一行的摘要（V18）：「地图语音 · 压低 · 详细」，关了写「关」 */
fun voiceSummary(u: NavVoice.Ui) = if (u.engine == NavVoice.Engine.OFF) "关" else listOf(u.engine.label, u.music.label, if (u.detail) "详细" else "简洁").joinToString(" · ")

/** 导航设置页：导航语音（G4） */
@Composable
fun VoiceCard() = SectionCard("导航语音") {
    val u by NavVoice.ui.collectAsStateWithLifecycle()
    SegmentedChoice(NavVoice.Engine.entries.map { Choice(it, it.label) }, u.engine, Modifier.fillMaxWidth()) { NavVoice.setEngine(it) }
    if (u.engine != NavVoice.Engine.OFF) {
        ListRow("播报时的音乐", icon = OrIcons.Sound, chevron = false)
        SegmentedChoice(NavVoice.Music.entries.map { Choice(it, it.label) }, u.music, Modifier.fillMaxWidth()) { NavVoice.setMusic(it) }
        ListRow("播报详细程度", icon = OrIcons.Info, chevron = false)
        SegmentedChoice(listOf(Choice(true, "详细"), Choice(false, "简洁")), u.detail, Modifier.fillMaxWidth()) { NavVoice.setDetail(it) }
        Note(when (u.engine) {
            NavVoice.Engine.SYSTEM -> "用手机的系统语音念导航提示。头盔耳机要连着「媒体音频」；打电话时不念"
            else -> "地图自己念。头盔耳机要连着「媒体音频」"
        } + if (u.music == NavVoice.Music.DUCK) "。压低不了的播放器请选「暂停」，念完自动接着放" else "。念完播放器自己接着放")
    }
    u.status?.let { Note(it, icon = OrIcons.Warning, color = or.warnText) }
}

/** 首页顶上一行：上次闪退了（G11、V14）。「查看」去关于与诊断，「知道了」只是首页不再提示 */
@Composable
fun CrashHomeBanner(nav: Nav) {
    val log by CrashLog.last.collectAsStateWithLifecycle()
    val seen by CrashLog.seen.collectAsStateWithLifecycle()
    if (log == null || seen) return
    Banner("上次 App 闪退了", BannerKind.WARN) {
        BannerAction("查看") { nav.open(Page.About) }
        BannerAction("知道了") { CrashLog.dismiss() }
    }
}

/** 关于与诊断里的闪退记录：看全文、复制、删除 */
@Composable
fun CrashSection() {
    val log by CrashLog.last.collectAsStateWithLifecycle()
    val l = log ?: return
    var open by remember { mutableStateOf(false) }
    val clip = LocalClipboardManager.current
    SectionCard("上次闪退") {
        ListRow(CrashLog.headline(l), icon = OrIcons.Warning, iconTint = or.warnText, subtitle = CrashLog.stamp(l), chevron = false)
        Row(Modifier.fillMaxWidth().padding(vertical = 8.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            ActionButton(if (open) "收起" else "看全文", { open = !open }, Modifier.weight(1f), kind = ButtonKind.OUTLINE)
            ActionButton("复制", { clip.setText(AnnotatedString(l)) }, Modifier.weight(1f), kind = ButtonKind.TONAL)
            ActionButton("删除", { CrashLog.clear() }, Modifier.weight(1f), kind = ButtonKind.DANGER)
        }
        if (open) Text(l, Modifier.fillMaxWidth().padding(bottom = 8.dp).clip(RoundedCornerShape(or.radius)).background(or.surface2).heightIn(max = 360.dp)
            .horizontalScroll(rememberScrollState()).padding(12.dp), fontSize = 11.sp, lineHeight = 15.sp, fontFamily = FontFamily.Monospace, color = or.ink)
    }
}
