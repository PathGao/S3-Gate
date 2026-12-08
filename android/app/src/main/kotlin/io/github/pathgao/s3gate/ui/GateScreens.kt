package io.github.pathgao.s3gate.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Slider
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.pathgao.s3gate.core.gate.link.GateState
import io.github.pathgao.s3gate.core.gate.link.Phase
import io.github.pathgao.s3gate.core.gate.log.ProtoLog
import io.github.pathgao.s3gate.core.gate.proto.Caps
import io.github.pathgao.s3gate.core.gate.proto.GateSettings
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.gate.proto.SettingGroup
import io.github.pathgao.s3gate.core.gate.proto.SettingKey
import io.github.pathgao.s3gate.core.gate.proto.SettingKind
import io.github.pathgao.s3gate.gate.DialCatalog
import io.github.pathgao.s3gate.gate.DialInfo
import io.github.pathgao.s3gate.gate.GateHub
import io.github.pathgao.s3gate.ui.components.Banner
import io.github.pathgao.s3gate.ui.components.BannerKind
import io.github.pathgao.s3gate.ui.components.BusyLine
import io.github.pathgao.s3gate.ui.components.Choice
import io.github.pathgao.s3gate.ui.components.ChoiceChips
import io.github.pathgao.s3gate.ui.components.ListRow
import io.github.pathgao.s3gate.ui.components.Note
import io.github.pathgao.s3gate.ui.components.ProgressRing
import io.github.pathgao.s3gate.ui.components.RowValue
import io.github.pathgao.s3gate.ui.components.SectionCard
import io.github.pathgao.s3gate.ui.components.SegmentedChoice
import io.github.pathgao.s3gate.ui.components.StatusBadge
import io.github.pathgao.s3gate.ui.components.Tone
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.time.LocalDateTime
import java.time.ZoneId
import java.time.format.DateTimeFormatter

/** 为什么现在不能从手机改；能改返回 null */
private fun lockedWhy(g: GateState, cap: Int): String? = when {
    g.phase == Phase.LEGACY -> "仪表固件不认识 App 的扩展命令，不能从手机改。请升级固件"
    g.phase != Phase.READY -> "连上仪表才能改"
    g.hello?.has(cap) != true -> "这台仪表的固件不支持"
    else -> null
}

/** 表盘圆形预览（固件 tools/export_dials.sh 导出的图）。没有图时画个空圆写「--」 */
@Composable
fun DialPreview(d: DialInfo?, palette: Int, size: Dp, modifier: Modifier = Modifier, selected: Boolean = false) {
    val bmp = d?.let { DialCatalog.preview(it, palette) }
    val ring = if (selected) Modifier.border(3.dp, or.blue, CircleShape) else Modifier.border(1.dp, or.line, CircleShape)
    Box(modifier.size(size).clip(CircleShape).background(androidx.compose.ui.graphics.Color.Black).then(ring), Alignment.Center) {
        if (bmp != null) Image(bmp.asImageBitmap(), d?.name, Modifier.size(size))
        else Text("--", color = androidx.compose.ui.graphics.Color.White)
    }
}

/** 表盘在界面上的名字：固件里的英文名 + 序号 */
/** 表盘的叫法：编号 + 中文描述（tools/dial_codes.json）；清单里没有编号时退回固件序号 + 名字 */
fun dialLabel(d: DialInfo) = if (d.code != null) "${d.code} · ${d.desc ?: d.name}" else "${d.index + 1} · ${d.name}"

/** S5 表盘：按模式列出表盘（预览图来自固件导出），点一下让仪表换；当前表盘下面选配色 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun DialsScreen(nav: Nav) {
    val g by GateHub.state.collectAsStateWithLifecycle()
    var mode by remember { mutableStateOf(g.mode ?: Mode.MOTO) }
    val locked = when {
        g.phase == Phase.LEGACY -> "仪表固件不认识 App 的扩展命令，不能从手机换表盘。请升级固件"
        g.phase != Phase.READY -> "连上仪表才能换表盘。下面是打包在 App 里的预览"
        else -> null
    }
    SubPage("表盘", nav::back) {
        SegmentedChoice(Mode.entries.map { Choice(it, it.label, ModeIcons.of(it)) }, mode) { mode = it }
        locked?.let { Banner(it, BannerKind.INFO) { if (g.phase != Phase.LEGACY) io.github.pathgao.s3gate.ui.components.BannerAction("查看仪表") { nav.go(Tab.DEVICE) } } }
        val all = DialCatalog.of(mode)
        if (all.isEmpty()) { Note("App 里没有打包表盘清单（固件仓库 tools/export_dials.sh）"); return@SubPage }
        // 仪表回报了表盘列表（能力位 18）：只列仪表上显示的，按列表顺序；仪表也只接受列表里的表盘
        val shown = g.dialLists[mode]?.items
        val list = shown?.mapNotNull { i -> all.firstOrNull { it.index == i } } ?: all
        val cur = g.dials?.getOrNull(mode.ordinal)
        val curDial = cur?.let { DialCatalog.find(mode, it) }
        val pending = g.pendingDial?.takeIf { it.first == mode }?.second

        SectionCard("当前表盘") {
            Row(Modifier.padding(vertical = 12.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(16.dp)) {
                DialPreview(curDial, curDial?.let { g.palettes[mode to it.index] } ?: 0, 120.dp)
                Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    Text(curDial?.let(::dialLabel) ?: "--", style = MaterialTheme.typography.titleMedium, color = or.ink)
                    Text(if (g.mode == mode) "仪表正在显示" else "切到${mode.label}模式时显示", fontSize = 13.sp, color = or.ink2)
                    if (curDial != null && curDial.palettes >= 2) {
                        val p = g.palettes[mode to curDial.index]
                        Text("配色 ${p?.let { "${it + 1}" } ?: "--"} / ${curDial.palettes}", fontSize = 13.sp, color = or.ink2)
                    }
                }
            }
            if (curDial != null && curDial.palettes >= 2) PaletteRow(g, curDial)
            else if (curDial != null) Note("这个表盘只有一套配色")
            if (curDial?.mode == Mode.CAR && curDial.name in io.github.pathgao.s3gate.core.phone.Spectrum.DIALS) MusicBarsRow()
        }

        SectionCard("${mode.label} · ${list.size} 个表盘", action = {
            if (g.hello?.has(Caps.DIAL_LIST) == true) io.github.pathgao.s3gate.ui.components.ActionButton("管理表盘", { nav.open(Page.DialManage) },
                kind = io.github.pathgao.s3gate.ui.components.ButtonKind.TONAL, size = io.github.pathgao.s3gate.ui.components.ButtonSize.SMALL)
        }) {
            Note(if (shown != null) "仪表上显示的表盘，按你排的顺序。点一下，仪表马上换。在「管理表盘」里选显示哪些" else "按编号排。点一下，仪表马上换。在仪表菜单里换了也会跟着变")
            FlowRow(Modifier.fillMaxWidth().padding(vertical = 8.dp), horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalArrangement = Arrangement.spacedBy(12.dp), maxItemsInEachRow = 3) {
                list.forEach { d ->
                    val on = d.index == cur
                    Column(Modifier.weight(1f).clip(RoundedCornerShape(or.radius))
                        .clickable(enabled = locked == null && pending == null && !on) { GateHub.requestDial(mode, d.index) }.padding(vertical = 6.dp),
                        horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(6.dp)) {
                        Box(contentAlignment = Alignment.Center) {
                            DialPreview(d, g.palettes[mode to d.index] ?: 0, 92.dp, selected = on)
                            if (pending == d.index) ProgressRing(null, size = 36.dp, stroke = 3.dp, color = or.blue)
                        }
                        Text(dialLabel(d), fontSize = 13.sp, color = if (on) or.ink else or.ink2, fontWeight = if (on) FontWeight.Bold else FontWeight.Normal,
                            maxLines = 1, overflow = TextOverflow.Ellipsis, textAlign = TextAlign.Center)
                        if (d.palettes >= 2) Text("${d.palettes} 套配色", fontSize = 11.sp, color = or.ink2)
                    }
                }
                // 最后一行补空位，免得少于 3 个的行被拉宽
                repeat((3 - list.size % 3) % 3) { Spacer(Modifier.weight(1f)) }
            }
        }
    }
}

/** 配色：每套一张小预览，点一下让仪表换（#SP，等 G,P） */
@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun PaletteRow(g: GateState, d: DialInfo) {
    val locked = lockedWhy(g, Caps.PALETTE)
    val cur = g.palettes[d.mode to d.index]
    val pending = g.pendingPalette?.takeIf { it.first == d.mode && it.second == d.index }?.third
    locked?.takeIf { g.phase == Phase.READY }?.let { Note("这台仪表的固件不支持换配色") }
    FlowRow(Modifier.fillMaxWidth().padding(bottom = 8.dp), horizontalArrangement = Arrangement.spacedBy(10.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        repeat(d.palettes) { p ->
            val on = p == cur
            Column(Modifier.width(64.dp).clip(RoundedCornerShape(or.radius))
                .clickable(enabled = locked == null && g.pendingPalette == null && !on) { GateHub.requestPalette(d.mode, d.index, p) }.padding(vertical = 4.dp),
                horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Box(contentAlignment = Alignment.Center) {
                    DialPreview(d, p, 56.dp, selected = on)
                    if (pending == p) ProgressRing(null, size = 28.dp, stroke = 3.dp, color = or.blue)
                }
                Text("配色 ${p + 1}", fontSize = 12.sp, color = if (on) or.ink else or.ink2, fontWeight = if (on) FontWeight.Bold else FontWeight.Normal)
            }
        }
    }
}

/** S7 仪表设置：设计文档 6.5 全表。显示的值只来自仪表回报 G,K；滑条松手才发，数字和齿比在对话框里改 */
@Composable
fun GateSettingsScreen(nav: Nav) {
    val g by GateHub.state.collectAsStateWithLifecycle()
    val locked = lockedWhy(g, Caps.SETTINGS)
    var editing by remember { mutableStateOf<SettingKey?>(null) }
    SubPage("仪表设置", nav::back) {
        when {
            locked != null -> Banner(locked, BannerKind.INFO) { if (g.phase != Phase.READY && g.phase != Phase.LEGACY) io.github.pathgao.s3gate.ui.components.BannerAction("查看仪表") { nav.go(Tab.DEVICE) } }
            !g.settingsLoaded -> BusyLine("正在读仪表上的设置…")
        }
        Note("显示的都是仪表上的值。改了以后等仪表回报才变；仪表不接受时会说原因")
        // 续航两项（协议 2.17）只在汽车模式下显示，不再进下面的「汽车」卡
        if ((g.pendingMode ?: g.mode) == Mode.CAR) SectionCard("续航") {
            FUEL_KEYS.mapNotNull { GateSettings.of(it) }.forEach { k -> SettingRow(k, g, locked == null) { editing = k } }
            Note("仪表能测出实际油耗时会自动用实测值，这里填的平均油耗只是兜底")
        }
        SettingGroup.entries.forEach { grp ->
            SectionCard(grp.label) {
                GateSettings.ALL.filter { it.group == grp && it.key !in FUEL_KEYS }.forEach { k -> SettingRow(k, g, locked == null) { editing = k } }
            }
        }
        SectionCard("音乐条条（C45、C46）") { MusicBarsRow() }
        Note("时区不在这里：连上时手机自动对时")
    }
    editing?.let { k -> EditSetting(k, g.settings[k.key]) { editing = null } }
}

/** 汽车续航用的两个设置键：油箱容量 L、平均油耗 x10 L/100km（协议 2.17） */
private val FUEL_KEYS = listOf("tank", "l100")

@Composable
private fun SettingRow(k: SettingKey, g: GateState, editable: Boolean, edit: () -> Unit) {
    val v = g.settings[k.key]
    val pending = k.key in g.pendingSettings
    val on = editable && v != null && !pending
    // 读完了仪表的设置还是没有这一键：固件老，不认（例如 2026-12-08 以前的固件没有夜间亮度 brn）
    val subtitle = if (editable && g.settingsLoaded && v == null) "这台仪表的固件没有这一项，请升级固件" else k.hint
    val tail: @Composable androidx.compose.foundation.layout.RowScope.() -> Unit = {
        if (pending) ProgressRing(null, size = 20.dp, stroke = 2.dp)
        RowValue(k.show(v))
    }
    when (k.kind) {
        SettingKind.SLIDER -> Column {
            ListRow(k.label, icon = settingIcon(k), subtitle = subtitle, enabled = on, trailing = tail)
            var x by remember(v) { mutableFloatStateOf(v?.toFloatOrNull() ?: k.min.toFloat()) }
            Slider(x, { x = it }, enabled = on, valueRange = k.sliderMin.toFloat()..k.max.toFloat(),
                onValueChangeFinished = { k.fromSlider(x).let { s -> x = s.toFloat(); GateHub.setSetting(k.key, s) } })
        }
        SettingKind.CHOICE -> Column(Modifier.padding(bottom = 8.dp)) {
            ListRow(k.label, icon = settingIcon(k), subtitle = subtitle, enabled = on, trailing = tail)
            ChoiceChips(k.choices.map { Choice(it.first, it.second) }, v?.toIntOrNull(), enabled = on) { GateHub.setSetting(k.key, it.toString()) }
        }
        else -> ListRow(k.label, icon = settingIcon(k), subtitle = subtitle, enabled = on, onClick = edit, trailing = tail)
    }
}

private fun settingIcon(k: SettingKey) = when (k.key) {
    "br", "brn" -> OrIcons.Device; "vol" -> OrIcons.Sound; "slp" -> OrIcons.Timer; "un" -> OrIcons.Distance; "nig" -> OrIcons.Schedule
    "whl" -> OrIcons.Distance; "hrm" -> OrIcons.Heart; "ftp", "cp", "wp", "base" -> OrIcons.Power; "fit" -> OrIcons.Schedule
    "kg", "bkg" -> OrIcons.Weight; "cda", "crr" -> OrIcons.Gears; "dt", "gr" -> OrIcons.Gears
    "tank", "fuel" -> OrIcons.Storage; "l100" -> OrIcons.Gears; "ctmp" -> OrIcons.Sensors
    else -> OrIcons.Warning
}

/** 数字、齿比、档位比：对话框里输入，写对了才能点确定 */
@Composable
private fun EditSetting(k: SettingKey, current: String?, close: () -> Unit) {
    var text by remember { mutableStateOf(k.toInput(current)) }
    val parsed = k.fromInput(text)
    val range = when {
        k.kind == SettingKind.TEXT -> k.hint
        else -> "范围 ${k.show(k.min.toString())} – ${k.show(k.max.toString())}" + if (k.zeroOff) "，填 0 = ${k.show("0")}" else ""
    }
    AlertDialog(onDismissRequest = close,
        title = { Text(k.label) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedTextField(text, { text = it }, singleLine = true, isError = parsed == null,
                    suffix = { if (k.kind != SettingKind.TEXT) Text(k.unit.trim()) })
                range?.let { Text(it, fontSize = 13.sp, color = if (parsed == null) or.err else or.ink2) }
            }
        },
        confirmButton = { io.github.pathgao.s3gate.ui.components.ActionButton("发给仪表", { parsed?.let { send(k, it) }; close() }, enabled = parsed != null) },
        dismissButton = { io.github.pathgao.s3gate.ui.components.ActionButton("取消", close, kind = io.github.pathgao.s3gate.ui.components.ButtonKind.OUTLINE) })
}

/** 发一个设置。手填 CP 或 W' 时同时把拟合时间 fit 清成 0（= 手填），B7 的拟合再写回日期 */
private fun send(k: SettingKey, v: String) {
    GateHub.setSetting(k.key, v)
    if (k.key == "cp" || k.key == "wp") GateHub.setSetting("fit", "0")
}

/** S8 骑手与车辆（自行车部分）：骑行模型和推荐档位用到的参数，键同 S7，值只认仪表回报 */
private val RIDER_KEYS = listOf("kg", "bkg", "ftp", "cp", "wp", "base", "hrm", "whl", "dt", "cda", "crr")

@Composable
fun RiderScreen(nav: Nav) {
    val g by GateHub.state.collectAsStateWithLifecycle()
    val locked = lockedWhy(g, Caps.SETTINGS)
    var editing by remember { mutableStateOf<SettingKey?>(null) }
    SubPage("骑手与车辆", nav::back) {
        when {
            locked != null -> Banner(locked, BannerKind.INFO) { if (g.phase != Phase.READY && g.phase != Phase.LEGACY) io.github.pathgao.s3gate.ui.components.BannerAction("查看仪表") { nav.go(Tab.DEVICE) } }
            !g.settingsLoaded -> BusyLine("正在读仪表上的设置…")
        }
        Note("这些参数存在仪表上，仪表每秒用它们算 W'bal、目标功率和推荐档位。改了以后等仪表回报才变")
        fun keys(vararg k: String) = k.mapNotNull { GateSettings.of(it) }
        SectionCard("骑手") { keys("kg", "ftp", "hrm").forEach { k -> SettingRow(k, g, locked == null) { editing = k } } }
        SectionCard("CP / W'") {
            keys("cp", "wp", "base").forEach { k -> SettingRow(k, g, locked == null) { editing = k } }
            val fit = g.settings["fit"]?.toLongOrNull()
            Note(when {
                fit == null -> "来源：--"
                fit == 0L -> "来源：手填。自动拟合（用历史记录算 CP/W'）在后面的版本做"
                else -> "来源：拟合于 " + java.text.SimpleDateFormat("yyyy-MM-dd", java.util.Locale.CHINA).format(java.util.Date(fit * 1000))
            })
            Note("基准功率不填时仪表用 0.75 × CP")
        }
        SectionCard("车") {
            keys("bkg", "whl", "dt", "cda", "crr").forEach { k -> SettingRow(k, g, locked == null) { editing = k } }
            gearSummary(g.settings["dt"])?.let { Note(it) }
        }
    }
    editing?.let { k -> EditSetting(k, g.settings[k.key]) { editing = null } }
}

/** 齿比一句话：几个牙盘几个飞轮，最轻、最重的组合 */
private fun gearSummary(dt: String?): String? {
    if (dt.isNullOrEmpty()) return "没填齿比：仪表只提示踏频偏离习惯，不给建议档位"
    val (f, r) = dt.split(':').takeIf { it.size == 2 }?.map { p -> p.split('/').mapNotNull { it.toIntOrNull() } } ?: return null
    if (f.isEmpty() || r.isEmpty()) return null
    return "牙盘 ${f.size} 个、飞轮 ${r.size} 个。最轻 ${f.min()}×${r.max()}，最重 ${f.max()}×${r.min()}"
}

private const val LOG_SHOWN = 300

/** S19 协议日志：实时滚动（最新在上）、导出成 tools/preview.sh --replay 能读的文本 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun ProtoLogScreen(nav: Nav) {
    val lines by GateHub.logLines.collectAsStateWithLifecycle()
    val ctx = LocalContext.current
    val scope = rememberCoroutineScope()
    var saved by remember { mutableStateOf<String?>(null) }
    val save = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("text/plain")) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        scope.launch {
            val text = GateHub.exportLog()
            val ok = withContext(Dispatchers.IO) { runCatching { ctx.contentResolver.openOutputStream(uri)!!.use { it.write(text.toByteArray()) } }.isSuccess }
            saved = if (ok) "已导出 ${text.lines().count { it.isNotEmpty() && !it.startsWith(";") }} 条" else "导出失败"
        }
    }
    SubPage("协议日志", nav::back, actions = {
        IconButton({ save.launch("s3gate-" + LocalDateTime.now().format(DateTimeFormatter.ofPattern("yyyyMMdd-HHmmss")) + ".log") }, enabled = lines.isNotEmpty()) {
            Icon(OrIcons.Download, "导出", tint = if (lines.isNotEmpty()) or.onHeader else or.onHeader2)
        }
        IconButton(GateHub::clearLog, enabled = lines.isNotEmpty()) { Icon(OrIcons.Delete, "清空", tint = if (lines.isNotEmpty()) or.onHeader else or.onHeader2) }
    }) {
        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            StatusBadge("${lines.size} 条", Tone.NEUTRAL)
            StatusBadge("> 手机发出", Tone.INFO, dot = false)
            StatusBadge("< 仪表发来", Tone.OK, dot = false)
        }
        saved?.let { Note(it, icon = OrIcons.Check) }
        Note("导出的文件在电脑上用 tools/preview.sh --replay 文件 表盘名，就能看到仪表在这段消息下的画面。只记本次打开 App 以来最近 2000 条")
        SectionCard(if (lines.size > LOG_SHOWN) "最近 $LOG_SHOWN 条（最新在上）" else "最新在上") {
            if (lines.isEmpty()) Note("还没有消息。连上仪表后，来往的每一条都记在这里")
            val zone = ZoneId.systemDefault()
            lines.asReversed().take(LOG_SHOWN).forEach { l ->
                // 'M' 行带整份载荷（几十 KB 的 base64），界面只显示开头，导出的文件里是全的
                Text(ProtoLog.line(l, zone).let { if (it.length > 300) it.take(300) + "…" else it }, Modifier.fillMaxWidth().padding(vertical = 2.dp), fontFamily = FontFamily.Monospace, fontSize = 12.sp,
                    color = if (l.tx) or.blue else or.ink, lineHeight = 16.sp)
            }
        }
    }
}
