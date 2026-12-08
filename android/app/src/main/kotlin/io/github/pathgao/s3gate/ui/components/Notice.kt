package io.github.pathgao.s3gate.ui.components

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import io.github.pathgao.s3gate.ui.OrIcons
import io.github.pathgao.s3gate.ui.or

/** 横条提示：断开、偏航、过期。颜色从不单独表意，条上总有图标和文字 */
enum class BannerKind { ERROR, WARN, ROAD, INFO }

/**
 * 横条提示：浅底 + 状态色图标 + 正文色字，右侧可放一个按钮（[BannerAction]）。ROAD（偏航、重新规划）是品牌蓝实底。
 * [stacked] 为 true 时按钮放在文字下面（文字或按钮比较长时用，免得把文字挤成很多行）。
 */
@Composable
fun Banner(text: String, kind: BannerKind, modifier: Modifier = Modifier, stacked: Boolean = false, action: (@Composable () -> Unit)? = null) {
    val (bg, fg, tint) = when (kind) {
        BannerKind.ERROR -> Triple(or.errSoft, or.ink, or.err)
        BannerKind.WARN -> Triple(or.warnSoft, or.ink, or.warnText)
        BannerKind.ROAD -> Triple(or.brand, or.onBrand, or.onBrand)
        BannerKind.INFO -> Triple(or.brandSoft, or.ink, or.brandText)
    }
    val icon = when (kind) { BannerKind.ERROR -> OrIcons.Error; BannerKind.WARN -> OrIcons.Warning; BannerKind.ROAD -> OrIcons.Navigation; BannerKind.INFO -> OrIcons.Info }
    val box = modifier.fillMaxWidth().clip(RoundedCornerShape(or.radius)).background(bg).heightIn(min = 52.dp)
    if (stacked && action != null) Column(box.padding(start = 14.dp, end = 12.dp, top = 12.dp, bottom = 12.dp)) {
        Row(verticalAlignment = Alignment.Top) {
            Icon(icon, null, Modifier.padding(end = 10.dp, top = 1.dp).size(20.dp), tint = tint)
            Text(text, Modifier.weight(1f), color = fg, style = MaterialTheme.typography.bodyMedium.copy(fontWeight = FontWeight.Medium))
        }
        Row(Modifier.fillMaxWidth().padding(top = 10.dp), horizontalArrangement = Arrangement.End) { action() }
    } else Row(box.padding(start = 14.dp, end = 8.dp, top = 8.dp, bottom = 8.dp), verticalAlignment = Alignment.CenterVertically) {
        Icon(icon, null, Modifier.padding(end = 10.dp).size(20.dp), tint = tint)
        Text(text, Modifier.weight(1f), color = fg, style = MaterialTheme.typography.bodyMedium.copy(fontWeight = FontWeight.Medium))
        action?.invoke()
    }
}

/**
 * 横条右侧的操作：一个看得出是按钮的小按钮（40 高，有底色或描边），不用纯文字。
 * 默认描边；这个状态下它就是唯一该做的事时传 primary = true（实心）。[color] 是旧参数，不再使用。
 */
@Composable
fun BannerAction(text: String, @Suppress("UNUSED_PARAMETER") color: Color = Color.Unspecified, primary: Boolean = false, onClick: () -> Unit) {
    ActionButton(text, onClick, Modifier.padding(start = 8.dp), kind = if (primary) ButtonKind.PRIMARY else ButtonKind.OUTLINE, size = ButtonSize.SMALL)
}
