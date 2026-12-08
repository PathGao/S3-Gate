package io.github.pathgao.s3gate.ui.components

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import io.github.pathgao.s3gate.ui.or

/**
 * 空状态和结果页：圆形图标 + 一句标题 + 一句说明（可省）+ 主按钮。
 * @param art 自定义插图（码表外形），给了就不画 [icon]
 */
@Composable
fun EmptyState(
    title: String,
    modifier: Modifier = Modifier,
    icon: ImageVector? = null,
    iconTint: Color = or.brandText,
    body: String? = null,
    art: (@Composable () -> Unit)? = null,
    action: (@Composable () -> Unit)? = null,
) {
    Column(modifier.fillMaxWidth().padding(vertical = 24.dp), horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(12.dp)) {
        when {
            art != null -> art()
            icon != null -> Box(Modifier.size(80.dp).clip(CircleShape).background(or.brandSoft), Alignment.Center) {
                Icon(icon, null, Modifier.size(40.dp), tint = iconTint)
            }
        }
        Text(title, style = MaterialTheme.typography.titleLarge, color = or.ink, textAlign = TextAlign.Center)
        body?.let { Text(it, Modifier.padding(horizontal = 16.dp), style = MaterialTheme.typography.bodyMedium, color = or.ink2, textAlign = TextAlign.Center) }
        action?.let { Box(Modifier.fillMaxWidth().padding(top = 8.dp), Alignment.Center) { it() } }
    }
}
