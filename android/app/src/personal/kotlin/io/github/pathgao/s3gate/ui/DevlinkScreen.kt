package io.github.pathgao.s3gate.ui

import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.pathgao.s3gate.core.devlink.Devlink
import io.github.pathgao.s3gate.devlink.DevlinkStatus
import io.github.pathgao.s3gate.devlink.DevlinkHub
import io.github.pathgao.s3gate.devlink.MqttLink
import io.github.pathgao.s3gate.gate.GateHub
import io.github.pathgao.s3gate.ui.components.ActionButton
import io.github.pathgao.s3gate.ui.components.ButtonKind
import io.github.pathgao.s3gate.ui.components.ListRow
import io.github.pathgao.s3gate.ui.components.Note
import io.github.pathgao.s3gate.ui.components.SectionCard
import kotlinx.coroutines.launch

/** 「开发调试」那一行状态：MQTT 连没连上、排队几帧、丢了几帧 */
fun devlinkLine(s: DevlinkStatus, enabled: Boolean): String {
    if (!enabled) return "关"
    val mqtt = when (s.link) { MqttLink.UP -> "MQTT 已连上"; MqttLink.CONNECTING -> "MQTT 连接中"; MqttLink.OFF -> "MQTT 没连上" }
    return "$mqtt · 排队 ${s.queued} 帧 · 丢了 ${s.dropped} 帧" + if (s.downDropped > 0) " · 命令丢了 ${s.downDropped} 条" else ""
}

/**
 * 开发调试（docs/devlink.md）：仪表的调试数据经 MQTT 转到服务器，电脑发来的命令转给仪表。默认关。
 * 一屏一个实心主按钮「保存」；热点的「发给仪表」是浅蓝次要按钮
 */
@Composable
fun DevlinkScreen(nav: Nav) {
    val c by DevlinkHub.config.collectAsStateWithLifecycle()
    val s by DevlinkHub.status.collectAsStateWithLifecycle()
    val g by GateHub.state.collectAsStateWithLifecycle()
    val scope = rememberCoroutineScope()

    var host by remember { mutableStateOf(c.host) }
    var port by remember { mutableStateOf(c.port.toString()) }
    var user by remember { mutableStateOf(c.user) }
    var pass by remember { mutableStateOf(c.pass) }
    var ca by remember { mutableStateOf(c.caPem) }
    var pin by remember { mutableStateOf(c.pin) }
    var ssid by remember { mutableStateOf(c.wifiSsid) }
    var wpass by remember { mutableStateOf(c.wifiPass) }

    val portN = port.trim().toIntOrNull()?.takeIf { it in 1..65535 }
    val pinN = Devlink.normalizePin(pin)
    val problem = when {
        portN == null -> "端口要填 1–65535"
        pinN == null -> "指纹要 64 位十六进制（冒号、空格可以留着）"
        else -> null
    }
    val changed = host != c.host || port != c.port.toString() || user != c.user || pass != c.pass || ca != c.caPem || pin != c.pin

    SubPage("开发调试", nav::back) {
        SectionCard(null) {
            ListRow("转发调试数据", icon = OrIcons.Code, subtitle = devlinkLine(s, c.enabled)) {
                Switch(c.enabled, { DevlinkHub.save(c.copy(enabled = it)) })
            }
            if (c.enabled) s.why?.let { Note(it, icon = OrIcons.Warning) }
        }
        Note("把仪表的日志、指标、崩溃记录转到服务器，再把电脑发来的命令转给仪表。只给开发用，平时关着")

        SectionCard("服务器") {
            Field("地址", host, { host = it })
            Field("端口", port, { port = it }, keyboard = KeyboardType.Number)
            Field("账号", user, { user = it })
            Field("密码", pass, { pass = it }, secret = true)
            Note("密码加密后存在手机上")
        }
        SectionCard("服务器证书") {
            Field("CA 证书（PEM）", ca, { ca = it }, lines = 4, mono = true)
            Field("指纹（SHA-256）", pin, { pin = it }, mono = true)
            Note("填一个就行：自签 CA 的证书，或服务器证书的指纹。两个都填时只认指纹")
        }
        problem?.let { Note(it, icon = OrIcons.Error, color = or.err) }
        ActionButton("保存", {
            DevlinkHub.save(c.copy(host = host.trim(), port = portN!!, user = user.trim(), pass = pass, caPem = ca.trim(), pin = pinN!!))
            pin = pinN; host = host.trim(); user = user.trim(); ca = ca.trim()
        }, Modifier.fillMaxWidth(), icon = OrIcons.Check, enabled = problem == null && changed, large = true)

        SectionCard("仪表连的热点") {
            Field("热点名", ssid, { ssid = it })
            Field("热点密码", wpass, { wpass = it }, secret = true)
            Note("仪表升级固件时连这个热点下载。一般填这台手机的热点")
            ActionButton("发给仪表", { scope.launch { GateHub.say(DevlinkHub.sendWifi(ssid.trim(), wpass)) } },
                Modifier.fillMaxWidth().padding(vertical = 8.dp), icon = OrIcons.Sync, kind = ButtonKind.TONAL,
                enabled = g.connected && ssid.isNotBlank())
            if (!g.connected) Note("连上仪表才能发")
        }
    }
}

@Composable
private fun Field(label: String, value: String, onChange: (String) -> Unit, keyboard: KeyboardType = KeyboardType.Text,
                  secret: Boolean = false, lines: Int = 1, mono: Boolean = false) {
    OutlinedTextField(value, onChange, Modifier.fillMaxWidth().padding(vertical = 6.dp), label = { Text(label) },
        singleLine = lines == 1, minLines = lines, maxLines = if (lines == 1) 1 else 8,
        visualTransformation = if (secret) PasswordVisualTransformation() else androidx.compose.ui.text.input.VisualTransformation.None,
        keyboardOptions = KeyboardOptions(keyboardType = if (secret) KeyboardType.Password else keyboard),
        textStyle = androidx.compose.material3.LocalTextStyle.current.let { if (mono) it.copy(fontFamily = FontFamily.Monospace, fontSize = 13.sp) else it })
}
