package io.github.pathgao.s3gate.ui

import android.Manifest
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.material3.Switch
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.pathgao.s3gate.core.gate.link.Phase
import io.github.pathgao.s3gate.core.gate.proto.Caps
import io.github.pathgao.s3gate.gate.GateHub
import io.github.pathgao.s3gate.phone.MusicSpectrum
import io.github.pathgao.s3gate.ui.components.ListRow
import io.github.pathgao.s3gate.ui.components.Note

/**
 * 「让条条跟着音乐动」（协议 2.18）：C45 car_waveclock、C46 car_wave 的当前表盘卡片和仪表设置页里各一行。
 * 录音权限只在用户打开开关时申请，不放进开机引导
 */
@Composable
fun MusicBarsRow() {
    val u by MusicSpectrum.ui.collectAsStateWithLifecycle()
    val g by GateHub.state.collectAsStateWithLifecycle()
    val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { MusicSpectrum.permissionResult(it) }
    val on = u.enabled && u.permission
    val sub = when {
        g.phase == Phase.READY && !g.has(Caps.SPECTRUM) -> "仪表固件不支持，升级后才能用。现在仪表用自己的麦克风听"
        on && !u.capturable -> "这台手机采不到系统声音，仪表会用自己的麦克风听"
        u.sending -> "正在把频谱发给仪表"
        on -> "手机放音乐、仪表显示 C45 或 C46 时，条条跟着跳"
        else -> "关着：仪表用自己的麦克风听，听不到就是一条平线"
    }
    ListRow("让条条跟着音乐动", icon = OrIcons.Play, subtitle = sub) {
        Switch(on, { want -> if (!want) MusicSpectrum.setEnabled(false) else if (u.permission) MusicSpectrum.setEnabled(true) else ask.launch(Manifest.permission.RECORD_AUDIO) })
    }
    Note("打开后，手机读系统正在放的声音的频谱，只有 16 段高低，不录音、不存。每秒 20 次发给仪表，约 0.8 KB/s。" +
        "要「录音」权限。只在仪表显示 C45、C46 而且手机在放音乐时才读，别的时候不读")
}
