package io.github.pathgao.s3gate.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.pathgao.s3gate.core.gate.link.Phase
import io.github.pathgao.s3gate.core.gate.proto.BindState
import io.github.pathgao.s3gate.core.gate.proto.Caps
import io.github.pathgao.s3gate.core.gate.proto.SensorKind
import io.github.pathgao.s3gate.core.sensor.Pairing
import io.github.pathgao.s3gate.core.state.orKeep
import io.github.pathgao.s3gate.gate.GateHub
import io.github.pathgao.s3gate.ride.SensorScan
import io.github.pathgao.s3gate.ui.components.ActionButton
import io.github.pathgao.s3gate.ui.components.Banner
import io.github.pathgao.s3gate.ui.components.BannerKind
import io.github.pathgao.s3gate.ui.components.ButtonKind
import io.github.pathgao.s3gate.ui.components.ButtonSize
import io.github.pathgao.s3gate.ui.components.ListRow
import io.github.pathgao.s3gate.ui.components.Note
import io.github.pathgao.s3gate.ui.components.ProgressRing
import io.github.pathgao.s3gate.ui.components.SectionCard
import io.github.pathgao.s3gate.ui.components.StatusBadge
import io.github.pathgao.s3gate.ui.components.Tone

private fun tone(s: BindState?) = when (s) { BindState.CONNECTED -> Tone.OK; BindState.LOST -> Tone.WARN; BindState.SEARCHING -> Tone.INFO; else -> Tone.NEUTRAL }

/**
 * S6 设备与传感器（设计文档 BK2）：仪表连哪个传感器由手机指定（#SB 带 MAC），状态以仪表回报 G,B 为准。
 * 手机只扫描广播给用户选，不连接传感器。OBD、BMS、胎压这一版仪表还不连，只显示状态。
 */
@Composable
fun SensorsScreen(nav: Nav) {
    val g by GateHub.state.collectAsStateWithLifecycle()
    val found by SensorScan.found.collectAsStateWithLifecycle()
    val ctx = LocalContext.current
    var p by remember { mutableStateOf(Pairing()) }
    fun on(e: Pairing.Event) { p = p.on(e).orKeep(p) }
    val usable = g.phase == Phase.READY && g.hello?.has(Caps.SENSOR_BIND) == true
    LaunchedEffect(usable) { on(if (usable) Pairing.Event.LinkUp else Pairing.Event.LinkDown) }
    DisposableEffect(Unit) { onDispose { SensorScan.stop() } }
    // 绑定结果：仪表回了 G,B（pendingBind 清掉）后看 MAC 对不对
    LaunchedEffect(g.pendingBind, g.sensors) {
        val k = p.kind; val t = p.target
        if (p.state == Pairing.State.PAIRING && k != null && !g.pendingBind.containsKey(k))
            on(Pairing.Event.PairResult(p.request, g.sensors[k]?.mac == t))
    }
    val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
        p.kind?.let { k -> SensorScan.start(ctx, k)?.let { why -> GateHub.say(why); on(Pairing.Event.StopScan) } }
    }
    fun scan(k: SensorKind) {
        on(Pairing.Event.StartScan(k))
        if (p.state != Pairing.State.SCANNING) return
        if (!GateHub.fake.value && !SensorScan.canScan(ctx)) { ask.launch(SensorScan.permissions()); return }
        SensorScan.start(ctx, k)?.let { why -> GateHub.say(why); on(Pairing.Event.StopScan) }
    }

    SubPage("设备与传感器", { SensorScan.stop(); nav.back() }) {
        when {
            g.phase != Phase.READY -> Banner("连上仪表才能绑定传感器。下面是上次的状态", BannerKind.INFO) {
                io.github.pathgao.s3gate.ui.components.BannerAction("查看仪表") { SensorScan.stop(); nav.go(Tab.DEVICE) }
            }
            !usable -> Banner("仪表固件不支持绑定传感器，请升级固件", BannerKind.WARN)
        }
        SectionCard("骑行传感器") {
            SensorKind.LIVE.forEach { k ->
                val link = g.sensors[k]
                val waiting = g.pendingBind.containsKey(k)
                ListRow(k.label, icon = sensorIcon(k), chevron = false,
                    subtitle = link?.mac ?: if (k == SensorKind.CSC) "没绑定：仪表会自动连附近第一个速度踏频传感器" else "没绑定") {
                    if (waiting) ProgressRing(null, size = 22.dp, stroke = 2.dp) else StatusBadge(link?.state?.label ?: "--", tone(link?.state))
                }
                if (usable && !waiting) {
                    androidx.compose.foundation.layout.Row(Modifier.fillMaxWidth().padding(start = 52.dp, bottom = 8.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        ActionButton(if (link?.mac == null) "添加" else "换一个", { scan(k) }, icon = if (link?.mac == null) OrIcons.Plus else OrIcons.Sync,
                            kind = ButtonKind.TONAL, size = ButtonSize.SMALL)
                        if (link?.mac != null) ActionButton("解绑", { GateHub.requestBind(k, null, null) }, kind = ButtonKind.DANGER, size = ButtonSize.SMALL)
                    }
                }
            }
        }
        val k = p.kind
        if (k != null && (p.state == Pairing.State.SCANNING || p.state == Pairing.State.PAIRING)) SectionCard("附近的${k.label}传感器") {
            if (found.isEmpty()) Note("正在找…传感器要醒着（转一下曲柄、戴上心率带）")
            found.forEach { s ->
                val bound = g.sensors[k]?.mac == s.mac
                ListRow(s.name ?: "没有名字", icon = sensorIcon(k), subtitle = "${s.mac} · 信号 ${s.rssi} dBm", chevron = false,
                    enabled = p.state == Pairing.State.SCANNING && !bound, onClick = {
                        on(Pairing.Event.Pair(k, s.mac))
                        if (p.state == Pairing.State.PAIRING) GateHub.requestBind(k, s.mac, s.name)
                    }) {
                    when {
                        p.state == Pairing.State.PAIRING && p.target == s.mac -> ProgressRing(null, size = 22.dp, stroke = 2.dp)
                        bound -> StatusBadge("已绑定", Tone.OK)
                    }
                }
            }
            ActionButton("停止搜索", { SensorScan.stop(); on(Pairing.Event.StopScan) }, Modifier.fillMaxWidth(), icon = OrIcons.Close, kind = ButtonKind.OUTLINE)
        }
        when (p.state) {
            Pairing.State.PAIRED -> Banner("仪表已经换成这个传感器", BannerKind.INFO) { io.github.pathgao.s3gate.ui.components.BannerAction("知道了") { on(Pairing.Event.Dismiss) } }
            Pairing.State.FAILED -> Banner("仪表没换成这个传感器", BannerKind.WARN) { io.github.pathgao.s3gate.ui.components.BannerAction("知道了") { on(Pairing.Event.Dismiss) } }
            else -> {}
        }
        SectionCard("其他设备") {
            listOf(SensorKind.OBD to "汽车 OBD 适配器，以后支持", SensorKind.BMS to "电摩电池管理，以后支持", SensorKind.TPMS to "胎压帽，以后支持").forEach { (kk, why) ->
                ListRow(kk.label, icon = OrIcons.Sensors, chevron = false, enabled = false, subtitle = why) { StatusBadge(g.sensors[kk]?.state?.label ?: "--", Tone.NEUTRAL) }
            }
        }
        Note("仪表只连这里绑定的那一个（按 MAC），附近别人的同类传感器不会连上")
    }
}
