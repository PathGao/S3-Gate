package io.github.pathgao.s3gate.ui.components

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import io.github.pathgao.s3gate.ui.Numeric
import io.github.pathgao.s3gate.ui.ZONES
import io.github.pathgao.s3gate.ui.or

/**
 * 区间分布条：按时间占比分段，段间 2 单位留白，段下写区间号和占比（太窄的段不写）。区间色和码表、光边一致。
 */
@Composable
fun ZoneBar(seconds: List<Int>, modifier: Modifier = Modifier, height: Int = 10) {
    val total = seconds.sum().coerceAtLeast(1)
    Column(modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Row(Modifier.fillMaxWidth().height(height.dp), horizontalArrangement = Arrangement.spacedBy(2.dp)) {
            seconds.forEachIndexed { i, s ->
                if (s > 0) Box(Modifier.weight(s.toFloat()).fillMaxSize().clip(RoundedCornerShape(if (or.dark) 3.dp else 1.dp)).background(ZONES[i]))
            }
        }
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(2.dp)) {
            seconds.forEachIndexed { i, s ->
                val pct = s * 100 / total
                if (s > 0) Text(if (pct >= 12) "Z${i + 1} $pct%" else if (pct >= 7) "Z${i + 1}" else "", Modifier.weight(s.toFloat()),
                    fontSize = 11.sp, color = or.ink2, textAlign = TextAlign.Center, maxLines = 1)
            }
        }
    }
}

/**
 * 区间分布明细：每个区间一行，区间号签 + 横条（按最长的区间归一）+ 占比 + 时长。单次详情用（Strava、Garmin 的区间柱）。
 */
@Composable
fun ZoneBreakdown(seconds: List<Int>, modifier: Modifier = Modifier) {
    val total = seconds.sum().coerceAtLeast(1)
    val max = seconds.max().coerceAtLeast(1)
    Column(modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        seconds.forEachIndexed { i, s ->
            Row(Modifier.fillMaxWidth().height(22.dp), verticalAlignment = Alignment.CenterVertically) {
                ZoneChip(i + 1, onZone = false, modifier = Modifier.width(30.dp))
                Box(Modifier.weight(1f).fillMaxHeight().padding(horizontal = 8.dp, vertical = 4.dp)) {
                    Box(Modifier.fillMaxHeight().fillMaxWidth((s.toFloat() / max).coerceAtLeast(.01f)).clip(RoundedCornerShape(if (or.dark) 4.dp else 1.dp)).background(ZONES[i]))
                }
                Text("${s * 100 / total}%", Modifier.width(40.dp), style = Numeric, fontSize = 14.sp, color = or.ink, textAlign = TextAlign.End)
                Text("%d:%02d".format(s / 60, s % 60), Modifier.width(52.dp), style = Numeric, fontSize = 14.sp, color = or.ink2, textAlign = TextAlign.End)
            }
        }
    }
}
