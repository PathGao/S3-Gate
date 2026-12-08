package io.github.pathgao.s3gate.ui.components

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import io.github.pathgao.s3gate.ui.Numeric
import io.github.pathgao.s3gate.ui.or

/**
 * 迷你折线（列表行里的路线、卡片里的趋势）：只画形状，没有轴。[area] 时线下铺同色渐隐面。
 */
@Composable
fun MiniChart(values: List<Float>, color: Color, modifier: Modifier = Modifier, area: Boolean = false, stroke: Dp = 2.dp) {
    Canvas(modifier) {
        if (values.size < 2) return@Canvas
        val lo = values.min(); val hi = values.max(); val span = (hi - lo).takeIf { it > 0f } ?: 1f
        val pad = stroke.toPx()
        val line = Path()
        values.forEachIndexed { i, v ->
            val x = i * size.width / (values.size - 1)
            val y = pad + (size.height - 2 * pad) * (1 - (v - lo) / span)
            if (i == 0) line.moveTo(x, y) else line.lineTo(x, y)
        }
        if (area) drawPath(Path().apply { addPath(line); lineTo(size.width, size.height); lineTo(0f, size.height); close() },
            Brush.verticalGradient(listOf(color.copy(alpha = .35f), color.copy(alpha = .04f))))
        drawPath(line, color, style = Stroke(stroke.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round))
    }
}

/**
 * 指标曲线：标题行（图标、名称、均值 / 最高），下面是带三条参考线、均值虚线和纵轴刻度的折线或面积图，底下是横轴刻度。
 * 单次详情的海拔剖面、心率、功率各一张（Strava、Garmin 的分图做法，不把三条线叠在一起）。
 */
@Composable
fun MetricChart(
    title: String, icon: ImageVector, color: Color, values: List<Float>, unit: String,
    modifier: Modifier = Modifier, area: Boolean = false, showAvg: Boolean = true, xLabels: List<String> = emptyList(), height: Dp = 96.dp,
) {
    val lo = values.min(); val hi = values.max(); val avg = values.average().toFloat()
    val grid = or.line; val ink2 = or.ink2
    Column(modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Icon(icon, null, Modifier.size(18.dp), tint = color)
            Text(title, Modifier.padding(start = 6.dp).weight(1f), fontSize = 14.sp, color = or.ink, fontWeight = FontWeight.Medium)
            if (showAvg) { Text("均 ", fontSize = 12.sp, color = ink2); Text("%.0f".format(avg), style = Numeric, fontSize = 15.sp, color = or.ink); Text("  最高 ", fontSize = 12.sp, color = ink2) }
            else Text("最高 ", fontSize = 12.sp, color = ink2)
            Text("%.0f".format(hi), style = Numeric, fontSize = 15.sp, color = or.ink); Text(" $unit", fontSize = 12.sp, color = ink2)
        }
        Row(Modifier.fillMaxWidth().height(height)) {
            Box(Modifier.weight(1f).fillMaxSize()) {
                val span = (hi - lo).takeIf { it > 0f } ?: 1f
                Canvas(Modifier.fillMaxSize()) {
                    for (k in 0..2) { val y = size.height * k / 2f; drawLine(grid, Offset(0f, y), Offset(size.width, y), 1.dp.toPx()) }
                    val line = Path()
                    values.forEachIndexed { i, v ->
                        val x = i * size.width / (values.size - 1); val y = size.height * (1 - (v - lo) / span)
                        if (i == 0) line.moveTo(x, y) else line.lineTo(x, y)
                    }
                    if (area) drawPath(Path().apply { addPath(line); lineTo(size.width, size.height); lineTo(0f, size.height); close() },
                        Brush.verticalGradient(listOf(color.copy(alpha = .45f), color.copy(alpha = .08f))))
                    drawPath(line, color, style = Stroke(1.8.dp.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round))
                    if (showAvg) { val y = size.height * (1 - (avg - lo) / span)
                        drawLine(ink2, Offset(0f, y), Offset(size.width, y), 1.dp.toPx(), pathEffect = PathEffect.dashPathEffect(floatArrayOf(6f, 6f))) }
                }
            }
            Column(Modifier.padding(start = 6.dp).fillMaxSize().weight(.12f), verticalArrangement = Arrangement.SpaceBetween) {
                Text("%.0f".format(hi), style = Numeric, fontSize = 11.sp, color = ink2)
                Text("%.0f".format(lo), style = Numeric, fontSize = 11.sp, color = ink2)
            }
        }
        if (xLabels.isNotEmpty()) Row(Modifier.fillMaxWidth().padding(end = 36.dp), horizontalArrangement = Arrangement.SpaceBetween) {
            xLabels.forEach { Text(it, style = Numeric, fontSize = 11.sp, color = ink2) }
        }
    }
}
