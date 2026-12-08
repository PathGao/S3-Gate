package io.github.pathgao.s3gate.ui.components

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import io.github.pathgao.s3gate.ui.Numeric
import io.github.pathgao.s3gate.ui.or

/**
 * 环形进度：灰轨 + 进度弧，中间放数字或图标。[fraction] 为 null 时画一段不停转的弧（不确定进度，用于定位中、核对中）。
 */
@Composable
fun ProgressRing(fraction: Float?, modifier: Modifier = Modifier, size: Dp = 44.dp, stroke: Dp = 4.dp, color: Color = or.brand,
                 track: Color = or.surface2, content: @Composable BoxScope.() -> Unit = {}) {
    if (fraction == null) {
        Box(modifier.size(size), Alignment.Center) {
            androidx.compose.material3.CircularProgressIndicator(Modifier.fillMaxSize(), color = color, trackColor = track, strokeWidth = stroke)
            content()
        }
        return
    }
    Box(modifier.size(size), Alignment.Center) {
        Canvas(Modifier.fillMaxSize()) {
            val w = stroke.toPx(); val d = this.size.minDimension - w
            val tl = Offset((this.size.width - d) / 2, (this.size.height - d) / 2)
            drawArc(track, 0f, 360f, false, tl, Size(d, d), style = Stroke(w))
            drawArc(color, -90f, 360f * fraction.coerceIn(0f, 1f), false, tl, Size(d, d), style = Stroke(w, cap = StrokeCap.Round))
        }
        content()
    }
}

/** 环形进度中间的百分比 */
@Composable
fun RingPercent(fraction: Float) = Text("${(fraction * 100).toInt()}", style = Numeric, fontSize = 13.sp, color = or.ink)

/** 条形进度：圆头细条 */
@Composable
fun ProgressBar(fraction: Float, modifier: Modifier = Modifier, color: Color = or.brand, height: Dp = 6.dp) {
    Box(modifier.fillMaxWidth().height(height).clip(RoundedCornerShape(height / 2)).background(or.surface2)) {
        Box(Modifier.fillMaxWidth(fraction.coerceIn(0f, 1f)).fillMaxSize().clip(RoundedCornerShape(height / 2)).background(color))
    }
}

/** 存储条的一段：名称、大小（GB）、颜色 */
data class Part(val name: String, val gb: Float, val color: Color)

/**
 * 存储条：分段条 + 图例（色点、名称、大小）。剩余空间是轨道色；不知道总量时（手机）[showFree] 关掉，不写剩余。
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun StorageBar(parts: List<Part>, totalGb: Float, modifier: Modifier = Modifier, showFree: Boolean = true) {
    val used = parts.sumOf { it.gb.toDouble() }.toFloat()
    Column(modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Row(Modifier.fillMaxWidth().height(12.dp).clip(RoundedCornerShape(6.dp)).background(or.surface2), horizontalArrangement = Arrangement.spacedBy(2.dp)) {
            parts.forEach { p -> if (p.gb > 0) Box(Modifier.weight(p.gb).fillMaxSize().background(p.color)) }
            if (totalGb > used) Box(Modifier.weight(totalGb - used))
        }
        FlowRow(horizontalArrangement = Arrangement.spacedBy(14.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
            parts.forEach { p -> Legend(p.color, p.name, gb(p.gb)) }
            if (showFree) Legend(or.surface2, "剩余", gb(totalGb - used))
        }
    }
}

private fun gb(v: Float) = if (v >= 1f) "%.1f GB".format(v) else "%.0f MB".format(v * 1000)

@Composable
private fun Legend(c: Color, name: String, value: String) = Row(verticalAlignment = Alignment.CenterVertically) {
    Box(Modifier.size(8.dp).clip(RoundedCornerShape(2.dp)).background(c))
    Text(" $name ", fontSize = 12.sp, color = or.ink2)
    Text(value, style = Numeric, fontSize = 13.sp, color = or.ink)
}

/** 一句话 + 环：卡片顶部的「正在…」状态 */
@Composable
fun BusyLine(text: String, modifier: Modifier = Modifier) = Row(modifier.padding(vertical = 4.dp), verticalAlignment = Alignment.CenterVertically) {
    ProgressRing(null, size = 18.dp, stroke = 2.dp)
    Text(text, Modifier.padding(start = 10.dp), fontSize = 14.sp, color = or.ink2)
}
