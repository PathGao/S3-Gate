package io.github.pathgao.s3gate.ui.components

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.Icon
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import io.github.pathgao.s3gate.ui.or

/** 徽章的语气。颜色从不单独表意，徽章上总有字 */
enum class Tone { OK, WARN, ERROR, ROAD, INFO, NEUTRAL }

private data class ToneColors(val bg: Color, val fg: Color)

@Composable
private fun colors(t: Tone) = when (t) {
    Tone.OK -> ToneColors(or.okSoft, or.ok)
    Tone.WARN -> ToneColors(or.warnSoft, or.warnText)
    Tone.ERROR -> ToneColors(or.errSoft, or.err)
    Tone.ROAD -> ToneColors(or.roadSoft, or.roadText)
    Tone.INFO -> ToneColors(or.brandSoft, or.brandText)
    Tone.NEUTRAL -> ToneColors(or.surface2, or.ink2)
}

/** 状态徽章：浅底胶囊 + 图标或圆点 + 两三个字（「已连接」「上传失败」「等你允许」），代替整句状态说明 */
@Composable
fun StatusBadge(text: String, tone: Tone, modifier: Modifier = Modifier, icon: ImageVector? = null, dot: Boolean = icon == null) {
    val c = colors(tone)
    Row(modifier.clip(CircleShape).background(c.bg).heightIn(min = 26.dp).padding(horizontal = 10.dp, vertical = 3.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(5.dp)) {
        when {
            icon != null -> Icon(icon, null, Modifier.size(15.dp), tint = c.fg)
            dot -> Dot(c.fg, 7.dp)
        }
        Text(text, fontSize = 13.sp, color = c.fg, fontWeight = FontWeight.Medium, maxLines = 1)
    }
}

/** 小圆点 */
@Composable
fun Dot(color: Color, size: Dp = 10.dp) = Box(Modifier.size(size).background(color, CircleShape))
