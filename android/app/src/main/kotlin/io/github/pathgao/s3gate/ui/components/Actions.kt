package io.github.pathgao.s3gate.ui.components

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.onClick
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import kotlinx.coroutines.launch
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import io.github.pathgao.s3gate.ui.Dims
import io.github.pathgao.s3gate.ui.or

/**
 * 按钮的分量（android/DESIGN.md「按钮」）。一屏只有一个实心主按钮：
 * - PRIMARY 主操作：实心品牌蓝，白字。ROAD、STRONG 是旧名字，样子和 PRIMARY 一样。
 * - TONAL 次要：浅蓝底、蓝字。
 * - OUTLINE 并列的另一个选择、「稍后」「跳过」：1.5 描边、正文字色。
 * - DANGER 破坏性操作：浅红底、红字，不铺满红底。
 * 能点的东西都用这几种之一，不用纯文字。
 */
enum class ButtonKind { PRIMARY, ROAD, STRONG, TONAL, OUTLINE, DANGER }

private data class BtnColors(val bg: Color, val fg: Color, val border: Color?)

@Composable
private fun btn(kind: ButtonKind) = when (kind) {
    ButtonKind.PRIMARY, ButtonKind.ROAD, ButtonKind.STRONG -> BtnColors(or.brand, or.onBrand, null)
    ButtonKind.TONAL -> BtnColors(or.brandSoft, or.brandText, null)
    ButtonKind.OUTLINE -> BtnColors(Color.Transparent, or.ink, or.outline)
    ButtonKind.DANGER -> BtnColors(or.errSoft, or.err, null)
}

/** 按钮高度：LARGE 56 全宽主按钮，MEDIUM 48 常规，SMALL 40 行内（列表行尾、横条右侧） */
enum class ButtonSize(val height: androidx.compose.ui.unit.Dp, val text: Int, val pad: Int) { SMALL(Dims.buttonSmall, 14, 14), MEDIUM(Dims.touch, 15, 18), LARGE(Dims.buttonLarge, 17, 20) }

/** 带图标的按钮。[large] 是旧参数，等于 size = LARGE */
@Composable
fun ActionButton(text: String, onClick: () -> Unit, modifier: Modifier = Modifier, icon: ImageVector? = null, kind: ButtonKind = ButtonKind.PRIMARY,
                 enabled: Boolean = true, large: Boolean = false, size: ButtonSize = if (large) ButtonSize.LARGE else ButtonSize.MEDIUM) {
    val c = btn(kind)
    Button(onClick, modifier.heightIn(min = size.height), enabled = enabled,
        shape = RoundedCornerShape(if (size == ButtonSize.SMALL) or.radius - 2.dp else or.radius + 2.dp),
        colors = ButtonDefaults.buttonColors(containerColor = c.bg, contentColor = c.fg, disabledContainerColor = or.surface2, disabledContentColor = or.ink2),
        border = c.border?.takeIf { enabled }?.let { BorderStroke(1.5.dp, it) }, contentPadding = PaddingValues(horizontal = size.pad.dp)) {
        icon?.let { Icon(it, null, Modifier.padding(end = 8.dp).size(if (size == ButtonSize.SMALL) 18.dp else 20.dp)) }
        Text(text, fontSize = size.text.sp, fontWeight = FontWeight.Bold, maxLines = 1)
    }
}

/** 只有图标的操作（48 触控区，块色圆底）。[desc] 给读屏 */
@Composable
fun IconAction(icon: ImageVector, desc: String, onClick: () -> Unit, modifier: Modifier = Modifier, kind: ButtonKind = ButtonKind.TONAL, enabled: Boolean = true) {
    val c = btn(kind)
    Box(modifier.size(Dims.touch).clip(CircleShape).background(if (enabled) c.bg else or.surface2).then(c.border?.let { Modifier.border(1.5.dp, it, CircleShape) } ?: Modifier)
        .clickable(enabled = enabled, onClick = onClick), Alignment.Center) {
        Icon(icon, desc, Modifier.size(22.dp), tint = if (enabled) c.fg else or.ink2)
    }
}

/**
 * 大号圆形操作（骑行中、导航中的拇指区：暂停、继续、结束）：72 圆 + 下方文字。Strava 记录页的做法。
 */
@Composable
fun BigAction(icon: ImageVector, label: String, onClick: () -> Unit, modifier: Modifier = Modifier, kind: ButtonKind = ButtonKind.PRIMARY, size: Int = 72) {
    val c = btn(kind)
    Column(modifier, horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(6.dp)) {
        Box(Modifier.size(size.dp).clip(CircleShape).background(c.bg).then(c.border?.let { Modifier.border(1.5.dp, it, CircleShape) } ?: Modifier)
            .clickable(onClick = onClick), Alignment.Center) {
            Icon(icon, label, Modifier.size((size * .42f).dp), tint = c.fg)
        }
        Text(label, fontSize = 13.sp, color = or.ink, fontWeight = FontWeight.Medium)
    }
}

/** 底部操作区：一排大号圆形操作，等分居中，文字底对齐 */
@Composable
fun ActionDock(modifier: Modifier = Modifier, content: @Composable () -> Unit) {
    Row(modifier.padding(vertical = 8.dp), horizontalArrangement = Arrangement.SpaceEvenly, verticalAlignment = Alignment.Bottom) { content() }
}

/**
 * 按住才生效的危险操作（结束导航、结束巡航，oil-ui 评审 V1）：按下后浅红底从左往右涨，按满 [holdMs] 毫秒才调 [onDone]；
 * 中途松手退回，什么都不做。高 64（行车中要点的按钮）。读屏用户的「双击」直接生效。
 */
@Composable
fun HoldButton(text: String, onDone: () -> Unit, modifier: Modifier = Modifier, icon: ImageVector? = io.github.pathgao.s3gate.ui.OrIcons.Stop, holdMs: Int = 1_000) {
    val c = btn(ButtonKind.DANGER)
    val p = androidx.compose.runtime.remember { androidx.compose.animation.core.Animatable(0f) }
    val scope = androidx.compose.runtime.rememberCoroutineScope()
    val done by androidx.compose.runtime.rememberUpdatedState(onDone)
    val shape = RoundedCornerShape(or.radius + 2.dp)
    Box(modifier.heightIn(min = Dims.drive).clip(shape).background(c.bg)
        .pointerInput(holdMs) {
            detectTapGestures(onPress = {
                val job = scope.launch {
                    p.snapTo(0f)
                    p.animateTo(1f, androidx.compose.animation.core.tween(holdMs, easing = androidx.compose.animation.core.LinearEasing))
                    done()
                    p.snapTo(0f)
                }
                tryAwaitRelease()
                if (job.isActive) { job.cancel(); scope.launch { p.animateTo(0f, androidx.compose.animation.core.tween(150)) } }
            })
        }
        .semantics(mergeDescendants = true) { role = Role.Button; onClick(text) { done(); true } }, Alignment.Center) {
        // 进度：同色系深一档的底从左往右涨
        Box(Modifier.matchParentSize()) {
            Box(Modifier.fillMaxHeight().fillMaxWidth(p.value).background(c.fg.copy(alpha = .22f)))
        }
        Row(Modifier.padding(horizontal = 20.dp), verticalAlignment = Alignment.CenterVertically) {
            icon?.let { Icon(it, null, Modifier.padding(end = 8.dp).size(22.dp), tint = c.fg) }
            Text(if (p.value > 0f) "继续按住…" else text, fontSize = 17.sp, fontWeight = FontWeight.Bold, color = c.fg, maxLines = 1)
        }
    }
}

/**
 * 失败提示（oil-ui 评审 V4、V5）：一句人话、一个能用的按钮；错误码和原始异常收进「详情」，点开才看。
 */
@Composable
fun ErrorBox(e: io.github.pathgao.s3gate.core.route.RouteError.Explained, onFix: () -> Unit, modifier: Modifier = Modifier, fixLabel: String = e.fix.label) {
    var open by androidx.compose.runtime.saveable.rememberSaveable { androidx.compose.runtime.mutableStateOf(false) }
    Column(modifier.fillMaxWidth().clip(RoundedCornerShape(or.radius)).background(or.errSoft).padding(14.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        Row(verticalAlignment = Alignment.Top) {
            Icon(io.github.pathgao.s3gate.ui.OrIcons.Error, null, Modifier.padding(end = 10.dp, top = 1.dp).size(20.dp), tint = or.err)
            Text(e.title, Modifier.weight(1f), color = or.ink, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
        }
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            ActionButton(fixLabel, onFix, Modifier.weight(1f), icon = io.github.pathgao.s3gate.ui.OrIcons.Refresh)
            if (e.detail != null) ActionButton(if (open) "收起" else "详情", { open = !open }, kind = ButtonKind.OUTLINE)
        }
        if (open) e.detail?.let {
            Text(it, color = or.ink2, fontSize = 12.sp, lineHeight = 16.sp, fontFamily = androidx.compose.ui.text.font.FontFamily.Monospace)
        }
    }
}
