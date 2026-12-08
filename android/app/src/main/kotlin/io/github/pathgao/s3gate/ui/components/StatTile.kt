package io.github.pathgao.s3gate.ui.components

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Shadow
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import io.github.pathgao.s3gate.ui.Numeric
import io.github.pathgao.s3gate.ui.ZONES
import io.github.pathgao.s3gate.ui.or

/**
 * 一个指标：数值、单位、名称，可带图标和区间号。
 * @param zone 1–7 时按区间上色（白天整格铺区间色，夜间底边色条）并写出区间号；0 没有区间
 * @param fill 白天整格的底色（距离格的橙、时长格的黑）；夜间不铺色，[glow] 决定读数是否用橙色发光
 * @param stale 数据过期或断开：数值变次要灰，不上区间色
 */
data class Stat(
    val value: String, val unit: String = "", val label: String,
    val icon: ImageVector? = null, val zone: Int = 0,
    val fill: TileFill = TileFill.PLAIN, val glow: Boolean = false, val stale: Boolean = false,
)

enum class TileFill { PLAIN, ROAD, STRONG }

/** 数值字号：S 摘要（22），M 卡片（30），L 骑行中的读数（40，居中） */
enum class TileSize(val value: Int, val unit: Int, val label: Int) { S(22, 12, 12), M(30, 13, 12), L(40, 13, 13) }

/** 夜间读数的橙色柔光（方向 B） */
@Composable
fun glow(): Shadow? = if (or.dark) Shadow(or.sky.copy(alpha = .5f), Offset.Zero, 18f) else null

/**
 * 指标块。每块是独立的圆角块（二级底色），靠 8 单位格间留白分开；白天有区间时整格铺区间色，夜间底边色条。
 * 相邻两块同色时也分得开（用户 2026-12-01：首页均心率、均功率两格同为 Z3 时连成一片）。
 */
@Composable
fun StatTile(s: Stat, modifier: Modifier = Modifier, size: TileSize = TileSize.M, minHeight: Dp = 0.dp) {
    val zc = if (s.zone > 0 && !s.stale) ZONES[s.zone - 1] else null
    val shape = RoundedCornerShape(or.tileRadius)
    val day = !or.dark
    val bg = when {
        !day -> or.surface2
        s.stale -> or.surface2
        zc != null -> zc
        else -> or.surface2
    }
    val bright = day && zc != null
    // 数据格一律中性底，不做成色块（色块会像按钮）；ROAD 只给数字上品牌色，夜间是发光浅蓝
    val fg = if (bright) or.onBright else or.ink
    val fg2 = if (bright) or.onBright else or.ink2
    val outlined = false
    val valueColor = when { s.stale -> or.ink2; s.fill == TileFill.ROAD || s.glow -> if (day) or.brandText else or.sky; else -> fg }
    Column(modifier.heightIn(min = minHeight).clip(shape).background(bg)
        .then(if (outlined) Modifier.border(1.dp, or.line, shape) else Modifier)
        .drawBehind { if (!day && zc != null) drawRect(zc, Offset(0f, this.size.height - 4.dp.toPx()), Size(this.size.width, 4.dp.toPx())) }
        .padding(horizontal = 12.dp, vertical = 10.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            s.icon?.let { Icon(it, null, Modifier.padding(end = 4.dp).size(16.dp), tint = fg2) }
            Text(s.label, Modifier.weight(1f), fontSize = size.label.sp, color = fg2, maxLines = 1, overflow = TextOverflow.Ellipsis)
            if (zc != null) ZoneChip(s.zone, onZone = day)
            else if (size == TileSize.L && s.unit.isNotEmpty()) Text(s.unit, fontSize = size.unit.sp, color = fg2)
        }
        if (size == TileSize.L) {
            Box(Modifier.fillMaxWidth().weight(1f, fill = false).heightIn(min = 48.dp), contentAlignment = Alignment.Center) {
                Text(s.value, style = Numeric.copy(shadow = if (valueColor == or.sky) glow() else null), fontSize = size.value.sp, color = valueColor, maxLines = 1)
            }
        } else {
            Spacer(Modifier.height(4.dp))
            Row(verticalAlignment = Alignment.Bottom) {
                Text(s.value, style = Numeric.copy(shadow = if (valueColor == or.sky) glow() else null), fontSize = size.value.sp, color = valueColor, maxLines = 1)
                if (s.unit.isNotEmpty()) Text(" ${s.unit}", Modifier.padding(bottom = (size.value / 8).dp), fontSize = size.unit.sp, color = fg2, maxLines = 1)
            }
        }
    }
}

/** 区间号签。白天：黑底白字（在区间色底上）；夜间：区间色底黑字（visual.md 第 1 节） */
@Composable
fun ZoneChip(zone: Int, modifier: Modifier = Modifier, onZone: Boolean = !or.dark) {
    val bg = if (onZone) or.inverse else ZONES[zone - 1]
    val fg = if (onZone) or.onInverse else or.onBright
    Text("Z$zone", modifier.clip(RoundedCornerShape(3.dp)).background(bg).padding(horizontal = 5.dp, vertical = 0.dp),
        style = Numeric, fontSize = 13.sp, color = fg, fontWeight = FontWeight.Bold, textAlign = androidx.compose.ui.text.style.TextAlign.Center)
}

/**
 * 指标块网格：按列数排，同一行等高，块间距取主题的 tileGap（白天 4、夜间 8）。
 * 骑行中的大读数、首页上次骑行、详情摘要都用它，保证相邻同色块之间总有留白。
 */
@Composable
fun TileGrid(stats: List<Stat>, modifier: Modifier = Modifier, columns: Int = 2, size: TileSize = TileSize.M, minHeight: Dp = 0.dp) {
    Column(modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(or.tileGap)) {
        stats.chunked(columns).forEach { row ->
            Row(Modifier.fillMaxWidth().height(IntrinsicSize.Min), horizontalArrangement = Arrangement.spacedBy(or.tileGap)) {
                row.forEach { StatTile(it, Modifier.weight(1f).fillMaxHeight(), size, minHeight) }
                repeat(columns - row.size) { Spacer(Modifier.weight(1f)) }
            }
        }
    }
}

/** 一行里的小指标（列表行、卡片里）：图标 + 数值 */
@Composable
fun MetaItem(icon: ImageVector, text: String, color: Color = or.ink2) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        Icon(icon, null, Modifier.size(14.dp), tint = color)
        Text(text, Modifier.padding(start = 3.dp), fontSize = 13.sp, color = color, maxLines = 1)
    }
}
