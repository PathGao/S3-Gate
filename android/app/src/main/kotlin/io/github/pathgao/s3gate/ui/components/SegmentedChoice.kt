package io.github.pathgao.s3gate.ui.components

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import io.github.pathgao.s3gate.ui.Dims
import io.github.pathgao.s3gate.ui.OrIcons
import io.github.pathgao.s3gate.ui.or

/** 一个选项：值、文字、可选图标 */
data class Choice<T>(val value: T, val label: String, val icon: ImageVector? = null)

/**
 * 分段按钮（2–4 个互斥选项：车型、记录筛选、公制 / 英制）：二级底槽，所有段等宽、一屏放下，不横向滑动。
 * 选中段是卡片底 + 品牌蓝描边 + 蓝字粗体。某段放不下「图标 + 字」时只去掉图标（每段单独判断，按当前字体缩放实测）；
 * 字还放不下就换行、段变高，不缩字号也不压扁。
 */
@Composable
fun <T> SegmentedChoice(options: List<Choice<T>>, value: T, modifier: Modifier = Modifier, enabled: Boolean = true, onPick: (T) -> Unit) {
    val measurer = rememberTextMeasurer()
    val style = TextStyle(fontSize = 15.sp, fontWeight = FontWeight.Bold)
    // 有一段放不下图标时，所有段一起去掉图标，免得一排里有的有图标有的没有
    BoxWithConstraints(modifier.fillMaxWidth()) {
        val n = options.size.coerceAtLeast(1)
        val seg = (maxWidth - 8.dp - 4.dp * (n - 1)) / n
        val density = LocalDensity.current
        val icons = options.all { o ->
            o.icon == null || with(density) { measurer.measure(o.label, style).size.width.toDp() } + 18.dp + 6.dp + 16.dp <= seg
        }
        Row(Modifier.fillMaxWidth().height(IntrinsicSize.Min).clip(RoundedCornerShape(or.radius)).background(or.surface2).padding(4.dp),
            horizontalArrangement = Arrangement.spacedBy(4.dp)) {
            options.forEach { o ->
                val on = o.value == value
                val shape = RoundedCornerShape(or.radius - 2.dp)
                Row(Modifier.weight(1f).fillMaxHeight().heightIn(min = Dims.touch - 4.dp).clip(shape).background(if (on) or.block else or.surface2)
                    .then(if (on) Modifier.border(1.5.dp, or.brand, shape) else Modifier)
                    .clickable(enabled = enabled && !on) { onPick(o.value) }.padding(horizontal = 8.dp, vertical = 6.dp),
                    verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.Center) {
                    val fg = if (on) or.brandText else if (enabled) or.ink else or.ink2
                    if (icons) o.icon?.let { Icon(it, null, Modifier.padding(end = 6.dp).size(18.dp), tint = fg) }
                    Text(o.label, color = fg, fontWeight = if (on) FontWeight.Bold else FontWeight.Medium, fontSize = 15.sp, textAlign = TextAlign.Center)
                }
            }
        }
    }
}

/**
 * 芯片组（多个选项里选一个，或快捷入口）：选中是强操作色底加对勾，未选是细线框。高 40，触控区按行距补到 48。
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun <T> ChoiceChips(options: List<Choice<T>>, value: T?, modifier: Modifier = Modifier, enabled: Boolean = true, onPick: (T) -> Unit) {
    FlowRow(modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        options.forEach { o -> Chip(o.label, o.icon, selected = o.value == value, enabled = enabled) { onPick(o.value) } }
    }
}

/** 单个芯片 */
@Composable
fun Chip(label: String, icon: ImageVector? = null, selected: Boolean = false, enabled: Boolean = true, onClick: () -> Unit) {
    val shape = CircleShape
    Row(Modifier.heightIn(min = 40.dp).clip(shape).background(if (selected) or.brand else Color.Transparent)
        .then(if (selected) Modifier else Modifier.border(1.5.dp, or.outline, shape))
        .clickable(enabled = enabled && !selected, onClick = onClick).padding(horizontal = 14.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        val fg = if (selected) or.onBrand else if (enabled) or.ink else or.ink2
        (if (selected) OrIcons.Check else icon)?.let { Icon(it, null, Modifier.size(18.dp), tint = fg) }
        Text(label, color = fg, fontSize = 15.sp, fontWeight = if (selected) FontWeight.Bold else FontWeight.Normal)
    }
}
