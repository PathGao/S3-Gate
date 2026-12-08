package io.github.pathgao.s3gate.ui

import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.graphics.vector.addPathNodes
import androidx.compose.ui.unit.dp
import io.github.pathgao.s3gate.core.gate.proto.Mode

/*
 * OrIcons（照抄 OpenRide）里没有摩托和汽车。汽车取 Google Material Icons（Filled，24 格，Apache-2.0）的 directions_car 路径，
 * 和 OrIcons 的 Material Symbols Rounded 是同一套图形语言；摩托自己画。
 */
private fun mi(name: String, d: String) = ImageVector.Builder(name, 24.dp, 24.dp, 24f, 24f).apply {
    addPath(addPathNodes(d), fill = SolidColor(Color.Black))
}.build()

object ModeIcons {
    /**
     * 摩托：Material 没有和 Symbols Rounded 同风格又能抄的摩托路径，这里用 2 单位圆头线条自己画（两轮、车架、座、把手），
     * 粗细对齐 Symbols 字重 400
     */
    val Moto = ImageVector.Builder("moto", 24.dp, 24.dp, 24f, 24f).apply {
        fun line(d: String) = addPath(addPathNodes(d), stroke = SolidColor(Color.Black), strokeLineWidth = 2f,
            strokeLineCap = StrokeCap.Round, strokeLineJoin = StrokeJoin.Round)
        line("M2 16.5a3 3 0 1 0 6 0a3 3 0 1 0 -6 0z")          // 后轮
        line("M16 16.5a3 3 0 1 0 6 0a3 3 0 1 0 -6 0z")         // 前轮
        line("M5 16.5l4.5-1.5")                                 // 后摇臂
        line("M19 16.5l-3.2-8.5h2.4")                           // 前叉、把手
        // 座、油箱、发动机：实心一块
        addPath(addPathNodes("M5.5 11h5.5l2-2h3l1.3 3.3-4.3 3.7h-3.5z"), fill = SolidColor(Color.Black))
    }.build()
    /** directions_car */
    val Car = mi("directions_car", "M18.92 6.01C18.72 5.42 18.16 5 17.5 5h-11c-.66 0-1.21.42-1.42 1.01L3 12v8c0 .55.45 1 1 1h1c.55 0 1-.45 1-1v-1h12v1c0 .55.45 1 1 1h1c.55 0 1-.45 1-1v-8l-2.08-5.99zM6.5 16c-.83 0-1.5-.67-1.5-1.5S5.67 13 6.5 13s1.5.67 1.5 1.5S7.33 16 6.5 16zm11 0c-.83 0-1.5-.67-1.5-1.5s.67-1.5 1.5-1.5 1.5.67 1.5 1.5-.67 1.5-1.5 1.5zM5 11l1.5-4.5h11L19 11H5z")

    fun of(m: Mode?) = when (m) { Mode.MOTO -> Moto; Mode.CAR -> Car; else -> OrIcons.Ride }
}
