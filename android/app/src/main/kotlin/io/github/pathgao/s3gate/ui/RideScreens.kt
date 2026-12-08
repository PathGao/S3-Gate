package io.github.pathgao.s3gate.ui

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.pathgao.s3gate.core.gate.link.GateState
import io.github.pathgao.s3gate.core.gate.proto.BindState
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.gate.proto.SensorKind
import io.github.pathgao.s3gate.core.record.PhoneRide
import io.github.pathgao.s3gate.core.record.Summary
import io.github.pathgao.s3gate.core.record.TrackRow
import io.github.pathgao.s3gate.gate.GateHub
import io.github.pathgao.s3gate.ride.ExportKind
import io.github.pathgao.s3gate.ride.Exporter
import io.github.pathgao.s3gate.ride.RideHub
import io.github.pathgao.s3gate.ride.RideUi
import io.github.pathgao.s3gate.ui.components.ActionButton
import io.github.pathgao.s3gate.ui.components.Choice
import io.github.pathgao.s3gate.ui.components.SegmentedChoice
import io.github.pathgao.s3gate.ui.components.ButtonSize
import io.github.pathgao.s3gate.ui.components.ExpandableCard
import io.github.pathgao.s3gate.ui.components.Banner
import io.github.pathgao.s3gate.ui.components.BannerKind
import io.github.pathgao.s3gate.ui.components.ButtonKind
import io.github.pathgao.s3gate.ui.components.Chip
import io.github.pathgao.s3gate.ui.components.EmptyState
import io.github.pathgao.s3gate.ui.components.ListRow
import io.github.pathgao.s3gate.ui.components.MetricChart
import io.github.pathgao.s3gate.ui.components.Note
import io.github.pathgao.s3gate.ui.components.ProgressRing
import io.github.pathgao.s3gate.ui.components.SectionCard
import io.github.pathgao.s3gate.ui.components.Stat
import io.github.pathgao.s3gate.ui.components.StatusBadge
import io.github.pathgao.s3gate.ui.components.TileFill
import io.github.pathgao.s3gate.ui.components.TileGrid
import io.github.pathgao.s3gate.ui.components.TileSize
import io.github.pathgao.s3gate.ui.components.Tone
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

// ---------- 小工具 ----------

private fun d1(v: Double?) = v?.let { "%.1f".format(Locale.ROOT, it) } ?: "--"
private fun i0(v: Number?) = v?.toString() ?: "--"
fun km(m: Double) = "%.2f".format(Locale.ROOT, m / 1000)

/** 心率区间 1..5（同固件 hr.c：最大心率的 60/70/80/90 %），没设最大心率是 0 */
fun hrZone(bpm: Int?, hrMax: Int?): Int {
    if (bpm == null || hrMax == null || hrMax <= 0) return 0
    return when { bpm * 10 < 6 * hrMax -> 1; bpm * 10 < 7 * hrMax -> 2; bpm * 10 < 8 * hrMax -> 3; bpm * 10 < 9 * hrMax -> 4; else -> 5 }
}

/** 功率区间 1..7（Coggan，同固件 model_zone），没设 FTP 是 0 */
fun powerZone(w: Int?, ftp: Int?): Int {
    if (w == null || ftp == null || ftp <= 0) return 0
    val r = w.toDouble() / ftp
    return when { r < .55 -> 1; r < .75 -> 2; r < .90 -> 3; r < 1.05 -> 4; r < 1.20 -> 5; r < 1.50 -> 6; else -> 7 }
}

fun hasLocation(c: Context) = c.checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED

private fun locationPermissions() = buildList {
    add(Manifest.permission.ACCESS_FINE_LOCATION); add(Manifest.permission.ACCESS_COARSE_LOCATION)
    if (Build.VERSION.SDK_INT >= 33) add(Manifest.permission.POST_NOTIFICATIONS)
}.toTypedArray()

// ---------- 首页 ----------

/**
 * 首页随模式变的卡片（设计文档 3.1）：自行车是传感器 + 实时数据；摩托、汽车是手机 GPS 数据（导航、OBD 在 B5、B6）。
 * 数据来自仪表 G,LR（App 前台时订阅）和手机 GPS；没有的写「--」。
 */
@Composable
fun RideCard(nav: Nav, g: GateState) {
    val r by RideHub.ui.collectAsStateWithLifecycle()
    val ctx = LocalContext.current
    val m = g.mode ?: r.mode
    val n = r.now
    val stale = n == null || !r.feedsOn && !g.connected
    SectionCard(if (m == Mode.BIKE) "传感器与实时数据" else "实时数据") {
        if (m == Mode.BIKE) SensorChips(g) { nav.open(Page.Sensors) }
        TileGrid(liveStats(m, n, r, g, stale), columns = 3, size = TileSize.S)
        if (!hasLocation(ctx)) Note("没有定位权限：仪表收不到手机车速、海拔，也不能记录轨迹。点「开始记录」时会申请")
        else if (!r.feedsOn) Note("连上仪表或开始记录后，手机定位才开（省电）")
        else if (m == Mode.BIKE && r.gradeQ == 1) Note("手机没有气压计：坡度只用 GPS 海拔，是粗略值")
    }
}

private fun liveStats(m: Mode?, n: TrackRow?, r: RideUi, g: GateState, stale: Boolean): List<Stat> {
    val speed = Stat(d1(n?.speed), "km/h", "车速", OrIcons.Speed, stale = stale)
    val alt = Stat(n?.alt?.let { "%.0f".format(it) } ?: "--", "m", "海拔", OrIcons.Ascent, stale = stale)
    return if (m == Mode.BIKE) {
        val hrMax = g.settings["hrm"]?.toIntOrNull(); val ftp = g.settings["ftp"]?.toIntOrNull()
        val grade = n?.grade?.let { "%.0f".format(it) } ?: "--"
        listOf(
            speed,
            Stat(i0(n?.cad), "rpm", "踏频", OrIcons.Cadence, stale = stale),
            Stat(i0(n?.hr), "bpm", "心率", OrIcons.Heart, zone = hrZone(n?.hr, hrMax), stale = stale),
            Stat(i0(n?.pwr), "W", "功率", OrIcons.Power, zone = powerZone(n?.pwr, ftp), stale = stale),
            Stat(grade, "%", if (r.gradeQ == 1) "坡度（粗略）" else "坡度", OrIcons.Ascent, stale = stale),
            Stat(i0(n?.ascM), "m", "累计爬升", OrIcons.Ascent, stale = stale),
        )
    } else listOf(
        speed, alt,
        Stat(n?.hdg?.toString() ?: "--", "°", "航向", OrIcons.Navigation, stale = stale),
    )
}

/** 三类传感器的连接点，点进 S6 */
@OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)
@Composable
private fun SensorChips(g: GateState, open: () -> Unit) {
    androidx.compose.foundation.layout.FlowRow(Modifier.fillMaxWidth().padding(vertical = 6.dp), horizontalArrangement = Arrangement.spacedBy(8.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp)) {
        SensorKind.LIVE.forEach { k ->
            val st = g.sensors[k]?.state
            Chip("${k.label} ${st?.label ?: "--"}", sensorIcon(k), selected = st == BindState.CONNECTED, onClick = open)
        }
    }
}

fun sensorIcon(k: SensorKind) = when (k) { SensorKind.HR -> OrIcons.Heart; SensorKind.PWR -> OrIcons.Power; SensorKind.CSC -> OrIcons.Cadence; else -> OrIcons.Sensors }

/** 首页底部：开始记录 / 记录中（点进 S12）。开始前要定位权限 */
@Composable
fun RecordEntry(nav: Nav, kind: ButtonKind = ButtonKind.PRIMARY) {
    val r by RideHub.ui.collectAsStateWithLifecycle()
    val ctx = LocalContext.current
    val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
        RideHub.permissionsChanged()
        if (hasLocation(ctx)) { RideHub.start(); nav.open(Page.Recording) } else GateHub.say("没有定位权限，不能记录轨迹")
    }
    when {
        r.ride.active || r.ride.state == PhoneRide.State.SAVING || r.ride.state == PhoneRide.State.SAVED || r.ride.state == PhoneRide.State.SAVE_FAILED ->
            ActionButton(when (r.ride.state) {
                PhoneRide.State.ACQUIRING -> "正在等定位…"
                PhoneRide.State.PAUSED -> "已暂停 ${hms(r.timerS)}"
                PhoneRide.State.SAVED -> "已保存，看摘要"
                else -> "记录中 ${hms(r.timerS)} · ${km(r.distM)} km"
            }, { nav.open(Page.Recording) }, Modifier.fillMaxWidth(), icon = OrIcons.Record, large = kind == ButtonKind.PRIMARY, kind = kind)
        else -> ActionButton("开始记录", {
            if (hasLocation(ctx)) { RideHub.start(); nav.open(Page.Recording) } else ask.launch(locationPermissions())
        }, Modifier.fillMaxWidth(), icon = OrIcons.Record, large = kind == ButtonKind.PRIMARY, kind = kind)
    }
}

// ---------- S12 记录中 ----------

@Composable
fun RecordingScreen(nav: Nav) {
    val r by RideHub.ui.collectAsStateWithLifecycle()
    val g by GateHub.state.collectAsStateWithLifecycle()
    var confirmStop by remember { mutableStateOf(false) }
    val st = r.ride.state
    SubPage(if (st == PhoneRide.State.SAVED) "已保存" else "记录", nav::back) {
        when (st) {
            PhoneRide.State.IDLE -> {
                EmptyState("没在记录", icon = OrIcons.Record, body = "回到首页点「开始记录」") {
                    ActionButton("回首页", { nav.go(Tab.RIDE) }, Modifier.fillMaxWidth(), icon = OrIcons.Back, large = true)
                }
                return@SubPage
            }
            PhoneRide.State.ACQUIRING -> Banner("正在等定位。到室外、离开高楼会快一些", BannerKind.INFO, stacked = true) {
                io.github.pathgao.s3gate.ui.components.BannerAction("不等定位，直接开始", primary = true) { RideHub.start(waitFix = false) }
            }
            PhoneRide.State.SAVE_FAILED -> Banner("保存失败", BannerKind.WARN) { io.github.pathgao.s3gate.ui.components.BannerAction("重试", primary = true) { RideHub.retrySave() } }
            PhoneRide.State.SAVING -> Row(verticalAlignment = Alignment.CenterVertically) { ProgressRing(null, size = 22.dp, stroke = 2.dp); Text("  正在保存…", color = or.ink) }
            else -> {}
        }
        if (st == PhoneRide.State.SAVED) { r.saved?.let { SavedCard(nav, it) }; return@SubPage }
        val n = r.now
        val m = r.mode
        TileGrid(listOf(
            Stat(hms(r.timerS), "", if (st == PhoneRide.State.PAUSED) "时长（已暂停）" else "时长", OrIcons.Timer, fill = TileFill.STRONG),
            Stat(km(r.distM), "km", "距离", OrIcons.Distance, fill = TileFill.ROAD),
        ), columns = 2, size = TileSize.L)
        TileGrid(liveStats(m, n, r, g, n == null), columns = 3, size = TileSize.S)
        SectionCard("数据来源") {
            val gpsTone = when (r.ride.gps) { PhoneRide.Gps.OK -> Tone.OK; PhoneRide.Gps.WEAK -> Tone.WARN; PhoneRide.Gps.NONE -> Tone.NEUTRAL }
            ListRow("手机定位", icon = OrIcons.Location, chevron = false, subtitle = n?.acc?.let { "精度 %.0f m".format(it) }) {
                StatusBadge(when (r.ride.gps) { PhoneRide.Gps.OK -> "好"; PhoneRide.Gps.WEAK -> "弱"; PhoneRide.Gps.NONE -> "没有" }, gpsTone)
            }
            ListRow("气压计", icon = OrIcons.Ascent, chevron = false, subtitle = if (r.hasBaro) "坡度、爬升用它" else "没有：坡度只用 GPS，粗略") {
                StatusBadge(if (r.hasBaro) "有" else "没有", if (r.hasBaro) Tone.OK else Tone.NEUTRAL)
            }
            ListRow("仪表", icon = OrIcons.Device, chevron = false, subtitle = if (r.ride.gateLost) "断开了：只记手机 GPS，连上后自动接上" else null) {
                StatusBadge(if (g.connected) "已连" else "未连接", if (g.connected) Tone.OK else if (r.ride.gateLost) Tone.WARN else Tone.NEUTRAL)
            }
            if (m == Mode.BIKE) SensorKind.LIVE.forEach { k ->
                val s = g.sensors[k]?.state
                ListRow(k.label, icon = sensorIcon(k), chevron = false) {
                    StatusBadge(s?.label ?: "--", when (s) { BindState.CONNECTED -> Tone.OK; BindState.LOST -> Tone.WARN; else -> Tone.NEUTRAL })
                }
            }
        }
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            when (st) {
                PhoneRide.State.RECORDING -> ActionButton("暂停", RideHub::pause, Modifier.weight(1f), icon = OrIcons.Pause, kind = ButtonKind.TONAL, large = true)
                PhoneRide.State.PAUSED -> ActionButton("继续", RideHub::resume, Modifier.weight(1f), icon = OrIcons.Play, large = true)
                else -> {}
            }
            if (st == PhoneRide.State.RECORDING || st == PhoneRide.State.PAUSED || st == PhoneRide.State.ACQUIRING)
                ActionButton("结束", { confirmStop = true }, Modifier.weight(1f), icon = OrIcons.Stop, kind = ButtonKind.DANGER, large = true)
        }
        if (st == PhoneRide.State.RECORDING) ActionButton("打标记", { RideHub.mark() }, Modifier.fillMaxWidth(), icon = OrIcons.Flag, kind = ButtonKind.OUTLINE)
    }
    if (confirmStop) AlertDialog(onDismissRequest = { confirmStop = false },
        title = { Text("结束这次记录？") },
        text = { Text(if (st == PhoneRide.State.ACQUIRING) "还没开始记，不会保存" else "结束后保存，可以在「记录」里导出") },
        confirmButton = { ActionButton("结束并保存", { confirmStop = false; RideHub.stop() }, kind = ButtonKind.DANGER) },
        dismissButton = { ActionButton("继续记录", { confirmStop = false }, kind = ButtonKind.OUTLINE) })
}

@Composable
private fun SavedCard(nav: Nav, s: Summary) {
    SummaryTiles(s)
    ActionButton("看详情和导出", { RideHub.done(); nav.back(); nav.go(Tab.HISTORY); nav.open(Page.Record(s.id)) }, Modifier.fillMaxWidth(), icon = OrIcons.History, large = true)
    ActionButton("完成", { RideHub.done(); nav.back() }, Modifier.fillMaxWidth(), icon = OrIcons.Check, kind = ButtonKind.OUTLINE)
}

@Composable
private fun SummaryTiles(s: Summary) {
    val list = mutableListOf(
        Stat(km(s.distM), "km", "距离", OrIcons.Distance, fill = TileFill.ROAD),
        Stat(hms(s.timerS), "", "时长", OrIcons.Timer),
        Stat(hms(s.movingS), "", "运动时间", OrIcons.Timer),
        Stat(d1(s.avgKmh), "km/h", "均速", OrIcons.Speed),
        Stat(d1(s.maxKmh), "km/h", "最高", OrIcons.Speed),
        Stat(i0(s.ascM), "m", "累计爬升", OrIcons.Ascent),
    )
    if (s.mode == Mode.BIKE) list += listOf(
        Stat(i0(s.avgHr), "bpm", "均心率", OrIcons.Heart), Stat(i0(s.maxHr), "bpm", "最大心率", OrIcons.Heart),
        Stat(i0(s.avgPwr), "W", "均功率", OrIcons.Power), Stat(i0(s.maxPwr), "W", "最大功率", OrIcons.Power),
        Stat(i0(s.avgCad), "rpm", "均踏频", OrIcons.Cadence),
    )
    TileGrid(list, columns = 3, size = TileSize.S)
}

// ---------- S13 记录列表 ----------

private val dayFmt get() = SimpleDateFormat("M月d日 EEE HH:mm", Locale.CHINA)
private val monthFmt get() = SimpleDateFormat("yyyy 年 M 月", Locale.CHINA)

@Composable
fun HistoryScreen(nav: Nav) {
    val list by RideHub.records.collectAsStateWithLifecycle()
    val r by RideHub.ui.collectAsStateWithLifecycle()
    var filter by remember { mutableStateOf<Mode?>(null) }
    TabPage("记录") {
        if (r.ride.active) Banner("正在记录 ${hms(r.timerS)}", BannerKind.INFO) {
            io.github.pathgao.s3gate.ui.components.BannerAction("打开") { nav.open(Page.Recording) }
        }
        // 四段等宽一屏放下（OnePlus 12 上横排芯片把「汽车」挤出了屏幕）
        SegmentedChoice(listOf(Choice<Mode?>(null, "全部")) + Mode.entries.map { Choice<Mode?>(it, it.label, ModeIcons.of(it)) }, filter) { filter = it }
        val shown = list.filter { filter == null || it.mode == filter }
        if (shown.isEmpty()) {
            EmptyState(if (list.isEmpty()) "还没有记录" else "这个车型还没有记录", Modifier.padding(top = 32.dp), icon = OrIcons.History,
                body = "每次出行点「开始记录」，轨迹存在手机上，可以导出 FIT、GPX、CSV") {
                if (list.isEmpty()) ActionButton("去开始记录", { nav.go(Tab.RIDE) }, Modifier.fillMaxWidth(), icon = OrIcons.Record, large = true)
                else ActionButton("看全部记录", { filter = null }, Modifier.fillMaxWidth(), kind = ButtonKind.OUTLINE)
            }
            return@TabPage
        }
        shown.groupBy { monthFmt.format(Date(it.startUtcMs)) }.forEach { (month, items) ->
            SectionCard("$month · ${items.size} 次 · ${km(items.sumOf { it.distM })} km") {
                items.forEach { s ->
                    ListRow(dayFmt.format(Date(s.startUtcMs)), icon = ModeIcons.of(s.mode),
                        subtitle = "${km(s.distM)} km · ${hms(s.timerS)} · ${mainMetric(s)}" + if (s.recovered) " · 补存" else "",
                        onClick = { nav.open(Page.Record(s.id)) })
                }
            }
        }
    }
}

/** 列表每行的一个主指标：自行车有功率看均功率、否则爬升；摩托看最高速；汽车看均速 */
private fun mainMetric(s: Summary) = when (s.mode) {
    Mode.BIKE -> s.avgPwr?.let { "均功率 $it W" } ?: "爬升 ${i0(s.ascM)} m"
    Mode.MOTO -> "最高 ${d1(s.maxKmh)} km/h"
    Mode.CAR -> "均速 ${d1(s.avgKmh)} km/h"
}

// ---------- 记录详情（S14 的 B3 部分：摘要、曲线、导出、删除） ----------

@OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)
@Composable
fun RecordScreen(nav: Nav, id: String) {
    val list by RideHub.records.collectAsStateWithLifecycle()
    val s = list.firstOrNull { it.id == id }
    val ctx = LocalContext.current
    val scope = rememberCoroutineScope()
    var confirmDelete by remember { mutableStateOf(false) }
    var busy by remember { mutableStateOf<ExportKind?>(null) }
    var pending by remember { mutableStateOf<File?>(null) }
    val save = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/octet-stream")) { uri ->
        val f = pending; pending = null
        if (uri != null && f != null) scope.launch {
            runCatching { withContext(Dispatchers.IO) { Exporter.saveTo(ctx, f, uri) } }
                .onSuccess { GateHub.say("已保存 ${f.name}") }.onFailure { GateHub.say("保存失败：${it.message}") }
        }
    }
    SubPage(s?.let { dayFmt.format(Date(it.startUtcMs)) } ?: "记录", nav::back) {
        if (s == null) {
            EmptyState("这条记录不在了", icon = OrIcons.History) { ActionButton("回记录列表", nav::back, Modifier.fillMaxWidth(), icon = OrIcons.Back, large = true) }
            return@SubPage
        }
        androidx.compose.foundation.layout.FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            StatusBadge(s.mode.label, Tone.INFO, icon = ModeIcons.of(s.mode))
            if (s.recovered) StatusBadge("App 被关掉后补存的", Tone.WARN)
        }
        SummaryTiles(s)
        val track by produceState<List<TrackRow>?>(null, id) { value = withContext(Dispatchers.IO) { RideHub.store().track(id) } }
        track?.let { t -> Charts(t, s) }
        SectionCard("导出") {
            ExportKind.entries.filter { it.allowed(s.mode) }.forEach { k ->
                ListRow(k.label, icon = OrIcons.Upload, chevron = false, subtitle = Exporter.fileName(s, k)) {
                    if (busy == k) ProgressRing(null, size = 22.dp, stroke = 2.dp)
                    else Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                        ActionButton("分享", {
                            busy = k
                            scope.launch {
                                runCatching { withContext(Dispatchers.IO) { Exporter.build(ctx, s, k) } }
                                    .onSuccess { Exporter.share(ctx, it, k) }.onFailure { GateHub.say("导出失败：${it.message}") }
                                busy = null
                            }
                        }, kind = ButtonKind.TONAL, size = ButtonSize.SMALL)
                        ActionButton("存到…", {
                            busy = k
                            scope.launch {
                                runCatching { withContext(Dispatchers.IO) { Exporter.build(ctx, s, k) } }
                                    .onSuccess { pending = it; save.launch(it.name) }.onFailure { GateHub.say("导出失败：${it.message}") }
                                busy = null
                            }
                        }, kind = ButtonKind.OUTLINE, size = ButtonSize.SMALL)
                    }
                }
            }
            Note("FIT 给 Strava、GoldenCheetah、佳明 Connect；GPX 给地图软件；CSV 是原始数据（zip）")
        }
        ActionButton("删除这条记录", { confirmDelete = true }, Modifier.fillMaxWidth(), icon = OrIcons.Delete, kind = ButtonKind.DANGER)
    }
    if (confirmDelete && s != null) AlertDialog(onDismissRequest = { confirmDelete = false },
        title = { Text("删除这条记录？") }, text = { Text("轨迹和数据都会删掉，不能恢复。导出过的文件不受影响") },
        confirmButton = { ActionButton("删除", { confirmDelete = false; RideHub.delete(s.id); nav.back() }, kind = ButtonKind.DANGER) },
        dismissButton = { ActionButton("取消", { confirmDelete = false }, kind = ButtonKind.OUTLINE) })
}

@Composable
private fun Charts(t: List<TrackRow>, s: Summary) {
    fun pick(f: (TrackRow) -> Double?): List<Float> {
        val v = t.mapNotNull(f)
        if (v.size < 2) return emptyList()
        val step = (v.size / 300).coerceAtLeast(1)
        return v.filterIndexed { i, _ -> i % step == 0 }.map { it.toFloat() }
    }
    val alt = pick { it.alt }; val spd = pick { it.speed }; val hr = pick { it.hr?.toDouble() }; val pw = pick { it.pwr?.toDouble() }
    if (alt.isEmpty() && spd.isEmpty()) return
    SectionCard("曲线") {
        Column(verticalArrangement = Arrangement.spacedBy(14.dp)) {
            if (alt.isNotEmpty()) MetricChart("海拔", OrIcons.Ascent, or.ink, alt, "m", area = true, showAvg = false)
            if (spd.isNotEmpty()) MetricChart("车速", OrIcons.Speed, or.brand, spd, "km/h")
            if (s.mode == Mode.BIKE && hr.isNotEmpty()) MetricChart("心率", OrIcons.Heart, or.err, hr, "bpm")
            if (s.mode == Mode.BIKE && pw.isNotEmpty()) MetricChart("功率", OrIcons.Power, or.blue, pw, "W")
        }
    }
}

/** debug 包启动参数用：等记录列表加载后打开最新一条 */
@Composable
fun LatestRecordOpener(nav: Nav, want: Boolean, done: () -> Unit) {
    val list by RideHub.records.collectAsStateWithLifecycle()
    LaunchedEffect(want, list) { if (want && list.isNotEmpty()) { nav.open(Page.Record(list.first().id)); done() } }
}

/**
 * 首页自行车卡：仪表骑行模型（G,LM，设计文档 5.5）和手机爬坡识别（free-climb 4.4、4.7）。
 * 换挡建议、W'bal、目标功率都是仪表算的，手机只显示；没数据「--」。
 */
@Composable
fun CoachCard(nav: Nav, g: GateState) {
    val r by RideHub.ui.collectAsStateWithLifecycle()
    val lm = r.model
    val c = r.climb
    val wp = g.settings["wp"]?.toIntOrNull()?.takeIf { it > 0 }
    val cp = g.settings["cp"]?.toIntOrNull()?.takeIf { it > 0 }
    val est = lm?.estPower != null
    val wbal = lm?.wbalJ?.let { w -> wp?.let { "${(w * 100 + it / 2) / it}" } }
    val tgt = if (lm?.tgtLo != null && lm.tgtHi != null) "${lm.tgtLo}–${lm.tgtHi}" else "--"
    val shift = when (lm?.shiftDir) { 1 -> "换重"; 2 -> "换轻"; else -> "--" }
    val gear = if (lm?.shiftDir != 0 && lm?.front != null && lm.rear != null) "${lm.front}×${lm.rear}" else ""
    val climbOn = c != null
    ExpandableCard("骑行模型与爬坡", icon = OrIcons.Coach, summary = "W'bal、目标功率、换挡建议、爬坡") {
        TileGrid(listOf(
            Stat(wbal ?: "--", if (wbal != null) "%" else "", "W'bal", OrIcons.Power, stale = lm == null),
            Stat(tgt, if (tgt != "--") "W" else "", if (est) "目标（估）" else "目标", OrIcons.Power, zone = lm?.zone ?: 0, stale = lm == null),
            Stat(shift, gear, if (lm?.tgtCad != null && lm.shiftDir != 0) "→ ${lm.tgtCad} rpm" else "换挡", OrIcons.Gears, stale = lm == null),
            Stat(if (climbOn) (if (c!!.phase == io.github.pathgao.s3gate.core.climb.ClimbPhase.SUMMIT) "登顶" else "第 ${c.idx} 段") else "--", "",
                "爬坡", OrIcons.Ascent, stale = !climbOn),
            Stat(if (climbOn) "%.2f".format(Locale.ROOT, c!!.doneM / 1000) else "--", if (climbOn) "km" else "", "坡上已骑", OrIcons.Distance, stale = !climbOn),
            Stat(if (climbOn) "${c!!.ascM.toInt()}" else "--", if (climbOn) "m" else "", "已爬升", OrIcons.Ascent, stale = !climbOn),
        ), columns = 3, size = TileSize.S)
        when {
            !g.connected -> Note("连上仪表后显示仪表算的 W'bal、目标功率和换挡建议")
            lm == null -> Note("仪表没回骑行模型数据（固件不支持骑行模型，或还在等第一条）")
            cp == null || wp == null -> Note("没填 CP 和 W'，W'bal 显示「--」。到「骑手与车辆」填")
            est -> Note("没有功率计：目标功率按估算功率给（标「估」），W'bal 不算")
        }
        if (g.settings["dt"].isNullOrEmpty() && g.connected) Note("没填齿比：只提示踏频偏离，不给建议档位。到「骑手与车辆」填")
        Note("爬坡一期只认已经在爬的坡：坡上骑够 300 m、长度 × 均坡到 3500 才确认（6% 的坡约 600 m），坡长和剩余量要等二期的前方剖面")
        ListRow("骑手与车辆", icon = OrIcons.Gears, subtitle = "CP/W'、齿比、体重", onClick = { nav.open(Page.Rider) })
    }
}
