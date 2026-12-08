package io.github.pathgao.s3gate.ui

import android.Manifest
import android.app.Activity
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.IntentSenderRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.pathgao.s3gate.core.gate.link.GateState
import io.github.pathgao.s3gate.core.gate.link.Phase
import io.github.pathgao.s3gate.gate.Cdm
import io.github.pathgao.s3gate.gate.DialCatalog
import io.github.pathgao.s3gate.gate.DebugGate
import io.github.pathgao.s3gate.gate.GateHub
import io.github.pathgao.s3gate.ui.components.ActionButton
import io.github.pathgao.s3gate.ui.components.Banner
import io.github.pathgao.s3gate.ui.components.BannerKind
import io.github.pathgao.s3gate.ui.components.ButtonKind
import io.github.pathgao.s3gate.ui.components.EmptyState
import io.github.pathgao.s3gate.ui.components.ExpandableCard
import io.github.pathgao.s3gate.ui.components.IconBox
import io.github.pathgao.s3gate.ui.components.ListRow
import io.github.pathgao.s3gate.ui.components.Note
import io.github.pathgao.s3gate.ui.components.ProgressRing
import io.github.pathgao.s3gate.ui.components.RowValue
import io.github.pathgao.s3gate.ui.components.SectionCard
import io.github.pathgao.s3gate.ui.components.StatusBadge
import io.github.pathgao.s3gate.ui.components.Tone

/**
 * 「仪表」标签（= OpenRide 的「码表」）：没关联过仪表时整页是找仪表（S2）。
 * 关联后：仪表卡（主角）→ 常用（表盘、车型）→ 收起来的「更多设置」（仪表设置、骑手与车辆、传感器、手机服务、诊断、重新看引导）
 */
@Composable
fun DeviceScreen(nav: Nav) {
    val g by GateHub.state.collectAsStateWithLifecycle()
    val bound by GateHub.bound.collectAsStateWithLifecycle()
    val fake by GateHub.fake.collectAsStateWithLifecycle()
    TabPage("仪表") {
        if (bound == null && !fake) { FindGate(); return@TabPage }
        GateCard(g)
        if (g.phase == Phase.LEGACY) Banner("仪表固件太旧，只能对时。请升级固件", BannerKind.WARN)
        SectionCard("常用") {
            val m = g.mode
            val cur = m?.let { md -> g.dials?.getOrNull(md.ordinal)?.let { DialCatalog.find(md, it) } }
            ListRow("表盘和配色", leading = { DialPreview(cur, cur?.let { g.palettes[it.mode to it.index] } ?: 0, 40.dp) },
                subtitle = cur?.let { "${it.mode.label} · ${dialLabel(it)}" } ?: "--", onClick = { nav.open(Page.Dials) })
            Text("车型", Modifier.padding(top = 10.dp, bottom = 8.dp), style = MaterialTheme.typography.labelMedium, color = or.ink2)
            ModeSwitch(g, Modifier.padding(bottom = 10.dp))
        }
        ExpandableCard("更多设置", icon = OrIcons.Gear, summary = "仪表设置、传感器、手机服务、诊断") {
            ListRow("仪表设置", icon = OrIcons.Gear, subtitle = "亮度、音量、熄屏、单位", onClick = { nav.open(Page.Settings) })
            ListRow("骑手与车辆", icon = OrIcons.Power, subtitle = "体重、FTP、CP/W'、齿比", onClick = { nav.open(Page.Rider) })
            val live = io.github.pathgao.s3gate.core.gate.proto.SensorKind.LIVE
            val nb = live.count { g.sensors[it]?.mac != null }
            val on = live.count { g.sensors[it]?.state == io.github.pathgao.s3gate.core.gate.proto.BindState.CONNECTED }
            ListRow("设备与传感器", icon = OrIcons.Sensors, subtitle = "速度踏频、心率、功率", onClick = { nav.open(Page.Sensors) }) {
                RowValue(if (g.sensors.isEmpty()) "--" else "绑定 $nb · 已连 $on")
            }
            ListRow("手机服务", icon = OrIcons.Phone, subtitle = "天气、来电、音乐、通知、日夜、底图", onClick = { nav.open(Page.Phone) })
            ListRow("固件", icon = OrIcons.Firmware, chevron = false) { RowValue(g.hello?.firmware ?: "--") }
            ListRow("对时", icon = OrIcons.Schedule, subtitle = "连上时、每小时、换时区时各对一次", chevron = false) {
                RowValue(g.clockSentUtcMs?.takeIf { g.connected }?.let(::hhmmss) ?: "--")
            }
            ListRow("关于与诊断", icon = OrIcons.Info, subtitle = "版本、协议日志", onClick = { nav.open(Page.About) })
            io.github.pathgao.s3gate.flavor.Flavor.DeviceRows(nav)
            ListRow("重新看新手引导", icon = OrIcons.Help, subtitle = "权限、配对、车型、导航", onClick = { Onboarding.open() })
        }
        if (fake) ActionButton("断开假仪表", GateHub::stopFake, Modifier.fillMaxWidth(), icon = OrIcons.Close, kind = ButtonKind.OUTLINE)
        else {
            // 仪表没开时 App 会一直在后台找它：「断开」停止找、App 照常用；「退出」再把 App 关掉，下次打开再连
            val off by GateHub.off.collectAsStateWithLifecycle()
            if (off) ActionButton("连接仪表", GateHub::connect, Modifier.fillMaxWidth(), icon = OrIcons.Bluetooth, kind = ButtonKind.OUTLINE)
            else ActionButton("断开仪表", GateHub::disconnect, Modifier.fillMaxWidth(), icon = OrIcons.Block, kind = ButtonKind.OUTLINE)
            ActionButton("退出 App", GateHub::quit, Modifier.fillMaxWidth(), icon = OrIcons.Close, kind = ButtonKind.OUTLINE)
            ActionButton("忘记这台仪表", GateHub::forget, Modifier.fillMaxWidth(), icon = OrIcons.Delete, kind = ButtonKind.DANGER)
        }
    }
}

/** 仪表卡：圆形表盘预览 + 名字 + 连接、电量徽章 */
@OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)
@Composable
private fun GateCard(g: GateState) {
    val bound by GateHub.bound.collectAsStateWithLifecycle()
    val name = g.deviceName ?: bound?.name ?: bound?.address ?: "--"
    val m = g.mode
    val cur = m?.let { md -> g.dials?.getOrNull(md.ordinal)?.let { DialCatalog.find(md, it) } }
    SectionCard(null) {
        Row(Modifier.padding(vertical = 12.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(16.dp)) {
            StatusDial(g, cur, 76.dp)
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(name, style = MaterialTheme.typography.titleMedium, color = or.ink)
                androidx.compose.foundation.layout.FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    LinkBadge(g)
                    val b = g.battery
                    StatusBadge(if (b?.percent != null) "电量 ${b.percent}%" + if (b.charging) " 充电中" else "" else "电量 --", Tone.NEUTRAL, icon = OrIcons.Battery)
                }
            }
        }
    }
}

/** 找仪表（S2）的过程：申请「附近的设备」权限 → 系统关联弹框（CDM）→ 记住。首页、仪表页、引导共用 */
enum class FindStep { INTRO, NO_PERMISSION, SEARCHING, FAILED }

class GateFinder(val step: FindStep, val why: String?, val start: () -> Unit, val openSettings: () -> Unit)

@Composable
fun rememberGateFinder(): GateFinder {
    val ctx = LocalContext.current
    val activity = ctx as Activity
    var step by remember { mutableStateOf(FindStep.INTRO) }
    var why by remember { mutableStateOf<String?>(null) }
    val pick = rememberLauncherForActivityResult(ActivityResultContracts.StartIntentSenderForResult()) { r ->
        val d = if (r.resultCode == Activity.RESULT_OK) Cdm.picked(r.data) else null
        if (d != null) { step = FindStep.INTRO; GateHub.bind(d.address, d.name) } else { why = "没有选仪表"; step = FindStep.FAILED }
    }
    val search = { step = FindStep.SEARCHING; Cdm.associate(activity, { pick.launch(IntentSenderRequest.Builder(it).build()) }) { why = it; step = FindStep.FAILED } }
    val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { r ->
        val needed = Build.VERSION.SDK_INT < 31 || r[Manifest.permission.BLUETOOTH_CONNECT] == true
        if (needed) search() else step = FindStep.NO_PERMISSION
    }
    return GateFinder(step, why, { ask.launch(permissions()) }) {
        ctx.startActivity(Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.fromParts("package", ctx.packageName, null)))
    }
}

/** 找仪表的主按钮：随步骤变成「找仪表」「再找一次」「去系统设置」或转圈 */
@Composable
fun FindGateButton(f: GateFinder, modifier: Modifier = Modifier) {
    when (f.step) {
        FindStep.INTRO, FindStep.FAILED -> ActionButton(if (f.step == FindStep.INTRO) "找仪表" else "再找一次", f.start, modifier.fillMaxWidth(), icon = OrIcons.Bluetooth, large = true)
        FindStep.NO_PERMISSION -> ActionButton("去系统设置打开权限", f.openSettings, modifier.fillMaxWidth(), icon = OrIcons.Gear, large = true)
        FindStep.SEARCHING -> Box(modifier.fillMaxWidth(), Alignment.Center) { ProgressRing(null, size = 40.dp) }
    }
}

@Composable
private fun FindGate() {
    val f = rememberGateFinder()
    val (title, body) = when (f.step) {
        FindStep.INTRO -> "还没有连仪表" to "仪表开机，放在手机旁边。点下面的按钮，系统会列出附近的仪表让你选"
        FindStep.NO_PERMISSION -> "需要「附近的设备」权限" to "没有这个权限，手机连不上仪表"
        FindStep.SEARCHING -> "正在找仪表…" to "在系统弹框里选你的仪表"
        FindStep.FAILED -> "没找到仪表" to (f.why ?: "--")
    }
    EmptyState(title, icon = OrIcons.Device, body = body) { FindGateButton(f) }
    ExpandableCard("我的仪表不在列表里", icon = OrIcons.Help) {
        Note("仪表要开机，屏幕亮着，离手机 1 米以内")
        Note("仪表同一时刻只接一台手机。别的 App 连着时，先在那边断开")
        Note("系统弹框里仪表的名字是 S3-Gate- 加四位编号")
    }
    if (DebugGate.available) FakeSwitch()
}

/** debug 包：连假仪表（设计文档第 7 节、S19）。模拟器没有蓝牙，靠它走通全部页面 */
@Composable
fun FakeSwitch() {
    val fake by GateHub.fake.collectAsStateWithLifecycle()
    var legacy by remember { mutableStateOf(DebugGate.legacy) }
    var ignore by remember { mutableStateOf(DebugGate.ignoreMode) }
    ExpandableCard("调试（只在 debug 包）", icon = OrIcons.Code) {
        ListRow("连接假仪表", icon = OrIcons.Code, subtitle = "内存里按协议回包，不用蓝牙") {
            Switch(fake, { if (it) GateHub.startFake() else GateHub.stopFake() })
        }
        ListRow("假仪表装作旧固件", subtitle = "不回 G,H，下次连接生效") {
            Switch(legacy, { legacy = it; DebugGate.legacy = it })
        }
        ListRow("假仪表不回切模式", subtitle = "测 2 秒超时，下次连接生效") {
            Switch(ignore, { ignore = it; DebugGate.ignoreMode = it })
        }
    }
}

private fun permissions() = buildList {
    if (Build.VERSION.SDK_INT >= 31) add(Manifest.permission.BLUETOOTH_CONNECT)
    if (Build.VERSION.SDK_INT >= 33) add(Manifest.permission.POST_NOTIFICATIONS)
}.toTypedArray()
