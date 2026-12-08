package io.github.pathgao.s3gate.ui

import android.content.Intent
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.Snackbar
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.pathgao.s3gate.BuildConfig
import io.github.pathgao.s3gate.core.gate.link.Phase
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.gate.GateHub
import kotlinx.coroutines.delay

/**
 * 底部四个标签（设计文档 3.1，结构对应 OpenRide 的「骑行 / 路线 / 记录 / 码表」）。
 * 第一个标签的名字和图标随车型变：图标和首页车型切换同一套；摩托叫「机车」，自行车叫「骑行」，汽车叫「驾驶」。
 * 车型取「正在切换的目标」优先，点了切换底栏立刻跟着变，仪表不接受时退回原值。
 */
enum class Tab { RIDE, ROUTES, HISTORY, DEVICE;
    fun label(m: Mode?) = when (this) { RIDE -> when (m) { Mode.MOTO -> "机车"; Mode.CAR -> "驾驶"; else -> "骑行" }; ROUTES -> "路线"; HISTORY -> "记录"; DEVICE -> "仪表" }
    fun icon(m: Mode?): ImageVector = when (this) { RIDE -> ModeIcons.of(m); ROUTES -> OrIcons.Route; HISTORY -> OrIcons.History; DEVICE -> OrIcons.Device }
}

/** 二级页。从标签页压栈，返回出栈 */
sealed interface Page {
    /** S3 首次设置：关联后选模式、看对时结果 */
    data object Setup : Page
    /** S19 关于与诊断：版本、能力位、协议日志入口、debug 包的假仪表 */
    data object About : Page
    /** S5 表盘和配色 */
    data object Dials : Page
    /** S5 表盘管理：仪表上显示哪些表盘、按什么顺序 */
    data object DialManage : Page
    /** S7 仪表设置（设计文档 6.5 全表） */
    data object Settings : Page
    /** S8 骑手与车辆（自行车部分：骑行模型的参数） */
    data object Rider : Page
    /** S19 里的协议日志 */
    data object ProtoLog : Page
    /** S6 设备与传感器 */
    data object Sensors : Page
    /** S12 记录中 */
    data object Recording : Page
    /** S18 手机服务（B5）：天气、来电、音乐、通知、日夜、底图 */
    data object Phone : Page
    /** 一次记录的详情和导出 */
    data class Record(val id: String) : Page
    /** G7 选路页（多路线对比、途经点、不走高速），G16 高德分享导入也进这里 */
    data object RoutePlan : Page
    /** 全屏图形导航（地图 SDK 导航视图）：导航、模拟导航、巡航中从路线页的导航卡片或首页进，返回不结束导航 */
    data object NavMap : Page
    /** 导航设置：导航语音、仪表地图开关、底图现状（从路线页收进来，V18） */
    data object NavSettings : Page
    /** 开发调试（只有个人版有内容，io.github.pathgao.s3gate.flavor.Flavor） */
    data object Debug : Page
}

/** 界面导航的唯一持有者：当前标签和二级页栈 */
class Nav {
    var tab by mutableStateOf(Tab.RIDE)
    val stack = mutableStateListOf<Page>()
    fun open(p: Page) { if (stack.lastOrNull() != p) stack += p }
    fun back() { stack.removeLastOrNull() }
    fun go(t: Tab) { stack.clear(); tab = t }
}

@Composable
fun AppRoot(nav: Nav) {
    val gate by GateHub.state.collectAsStateWithLifecycle()
    val setup by GateHub.setupPending.collectAsStateWithLifecycle()
    val ctx = androidx.compose.ui.platform.LocalContext.current
    LaunchedEffect(Unit) { Onboarding.init(ctx) }
    val onboarding = Onboarding.showing == true
    BackHandler(nav.stack.isNotEmpty() && !onboarding) { nav.back() }
    // 刚关联的仪表握手完成后进首次设置（引导开着时由引导里的选车型代替）
    LaunchedEffect(setup, gate.phase, onboarding) {
        if (!onboarding && setup && (gate.phase == Phase.READY || gate.phase == Phase.LEGACY)) { GateHub.setupShown(); nav.open(Page.Setup) }
    }
    if (Onboarding.showing == null) { Box(Modifier.fillMaxSize().background(or.bg)); return }
    if (onboarding) { OnboardingFlow(nav); return }

    Box(Modifier.fillMaxSize().background(or.bg)) {
        when (nav.stack.lastOrNull()) {
            null -> Column(Modifier.fillMaxSize()) {
                Box(Modifier.weight(1f)) {
                    when (nav.tab) {
                        Tab.RIDE -> HomeScreen(nav)
                        Tab.ROUTES -> RoutesScreen(nav)
                        Tab.HISTORY -> HistoryScreen(nav)
                        Tab.DEVICE -> DeviceScreen(nav)
                    }
                }
                TabBar(nav, gate.pendingMode ?: gate.mode)
            }
            Page.Setup -> SetupScreen(nav)
            Page.About -> AboutScreen(nav)
            Page.Dials -> DialsScreen(nav)
            Page.DialManage -> DialManageScreen(nav)
            Page.Settings -> GateSettingsScreen(nav)
            Page.Rider -> RiderScreen(nav)
            Page.ProtoLog -> ProtoLogScreen(nav)
            Page.Sensors -> SensorsScreen(nav)
            Page.Recording -> RecordingScreen(nav)
            Page.Phone -> PhoneServicesScreen(nav)
            Page.RoutePlan -> RoutePlanScreen(nav)
            Page.NavMap -> NavMapScreen(nav)
            Page.NavSettings -> NavSettingsScreen(nav)
            Page.Debug -> io.github.pathgao.s3gate.flavor.Flavor.DebugScreen(nav)
            is Page.Record -> RecordScreen(nav, (nav.stack.last() as Page.Record).id)
        }
        NoticeBar(Modifier.align(Alignment.BottomCenter).navigationBarsPadding().padding(bottom = 72.dp))
        LatestRecordOpener(nav, DebugStart.openLatest) { DebugStart.openLatest = false }
    }
}

@Composable
private fun TabBar(nav: Nav, mode: Mode?) {
    Column(Modifier.fillMaxWidth().background(or.bg).navigationBarsPadding()) {
        HorizontalDivider(color = or.line)
        Row(Modifier.fillMaxWidth().height(64.dp)) {
            Tab.entries.forEach { t ->
                val on = t == nav.tab
                Column(Modifier.weight(1f).fillMaxSize().clickable { nav.go(t) }, horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.Center) {
                    // 选中：浅蓝胶囊 + 品牌蓝图标 + 粗字
                    Box(Modifier.size(width = 56.dp, height = 30.dp).background(if (on) or.brandSoft else or.bg, RoundedCornerShape(15.dp)), Alignment.Center) {
                        Icon(t.icon(mode), null, Modifier.size(22.dp), tint = if (on) or.brandText else or.ink2)
                    }
                    Text(t.label(mode), fontSize = 12.sp, color = if (on) or.ink else or.ink2, fontWeight = if (on) FontWeight.Bold else FontWeight.Normal)
                }
            }
        }
    }
}

/** 被拒的操作、超时说一句原因，3 秒后消失 */
@Composable
private fun NoticeBar(modifier: Modifier) {
    val n by GateHub.notice.collectAsStateWithLifecycle()
    LaunchedEffect(n) { if (n != null) { delay(3_000); GateHub.clearNotice() } }
    n?.let { Snackbar(modifier.padding(horizontal = 16.dp), containerColor = or.inverse, contentColor = or.onInverse) { Text(it) } }
}

/**
 * debug 包的启动参数，给模拟器截图和 B3 验收脚本用：
 * `adb shell am start -n io.github.pathgao.s3gate/.MainActivity --es tab device --ez fake true [--es page dials|settings|rider|log|about|sensors|recording|latest]`
 * 另外：`--es mode bike|moto|car`（假仪表菜单里提交该模式第一个表盘）、`--es bind all`（假仪表绑上三个假传感器）、
 * `--es ride start|nofix|pause|resume|stop|done|mark`、`--es rider demo`（假仪表填上 CP/W'/FTP/齿比）、`--es export all`（最新一条记录的三种导出写到 cache/exports）
 * B5：`--es nav demo|stop`（演示路线）、`--es note wechat`（打开转发并模拟一条微信通知）、`--es tap T,A|T,W|T,M,Q`（模拟仪表上的操作）、`--es page phone`、`--es page dialmanage`（表盘管理）、
 * `--ez dumplog true`（协议日志写到 cache/protolog.log）
 * 全彩地图：`--es dial <表盘名>`（假仪表菜单里提交这个表盘，如 darkmap）；仪表的 G,MS 用 `--es tap "G,MS,…"` 让假仪表发
 */
object DebugStart {
    var openLatest by mutableStateOf(false)

    fun apply(i: Intent?, nav: Nav) {
        if (!BuildConfig.DEBUG || i == null) return
        i.getStringExtra("tab")?.let { t -> Tab.entries.firstOrNull { it.name.equals(t, true) }?.let { nav.go(it) } }
        // 新手引导：`--es onboard show|<步骤名>|done`。带了别的截图参数、没写 onboard 时，这一次不自动弹引导
        when (val o = i.getStringExtra("onboard")) {
            null -> if (i.extras?.keySet()?.isNotEmpty() == true) Onboarding.suppressed = true
            "done" -> Onboarding.suppressed = true
            else -> Onboarding.open(OnbStep.entries.indexOfFirst { it.name.equals(o, true) }.coerceAtLeast(0))
        }
        if (i.getBooleanExtra("fake", false)) GateHub.startFake()
        // `--es gate down|up`：假仪表断开 / 再连上（不解绑）
        when (i.getStringExtra("gate")) { "down" -> GateHub.fakeLink(false); "up" -> GateHub.fakeLink(true) }
        i.getStringExtra("mode")?.let { m ->
            Mode.entries.firstOrNull { it.name.equals(m, true) }?.let { io.github.pathgao.s3gate.gate.DebugGate.commitOnDevice(it, firstDial(it), GateHub.dispatcher) }
        }
        i.getStringExtra("dial")?.let { n ->
            io.github.pathgao.s3gate.gate.DialCatalog.dials.firstOrNull { it.name == n && !it.side }
                ?.let { io.github.pathgao.s3gate.gate.DebugGate.commitOnDevice(it.mode, it.index, GateHub.dispatcher) }
        }
        if (i.getStringExtra("bind") == "all") io.github.pathgao.s3gate.core.gate.proto.SensorKind.LIVE.forEach { k ->
            io.github.pathgao.s3gate.gate.DebugGate.fakeSensors().firstOrNull { it.kind == k }?.let { GateHub.requestBind(k, it.mac, it.name) }
        }
        when (i.getStringExtra("ride")) {
            "start" -> io.github.pathgao.s3gate.ride.RideHub.start(); "nofix" -> io.github.pathgao.s3gate.ride.RideHub.start(false)
            "pause" -> io.github.pathgao.s3gate.ride.RideHub.pause(); "resume" -> io.github.pathgao.s3gate.ride.RideHub.resume()
            "stop" -> io.github.pathgao.s3gate.ride.RideHub.stop(); "done" -> io.github.pathgao.s3gate.ride.RideHub.done()
            "mark" -> io.github.pathgao.s3gate.ride.RideHub.mark()
        }
        // 骑手参数示例：CP 250 W、W' 20 kJ、FTP 240 W、2×11 齿比（模拟器截图用）
        if (i.getStringExtra("rider") == "demo") listOf("cp" to "250", "wp" to "20000", "ftp" to "240",
            "dt" to "34/50:34/30/27/24/21/19/17/15/13/12/11").forEach { (k, v) -> GateHub.setSetting(k, v) }
        if (i.getStringExtra("export") == "all") io.github.pathgao.s3gate.ride.RideHub.exportLatest()
        when (i.getStringExtra("nav")) { "demo" -> io.github.pathgao.s3gate.phone.PhoneHub.startDemo(); "stop" -> io.github.pathgao.s3gate.phone.PhoneHub.stopNav()
            // 图形导航页截图用：`--es nav amapsim|amap --es to "<纬度>,<经度>"`（GCJ-02）地图模拟 / 真导航到这点；`--es nav cruise` 巡航
            "amapsim", "amap" -> i.getStringExtra("to")?.split(",")?.mapNotNull { it.trim().toDoubleOrNull() }?.takeIf { it.size == 2 }?.let { (la, lo) ->
                io.github.pathgao.s3gate.phone.PhoneHub.navigate(io.github.pathgao.s3gate.nav.Place("测试终点", null, io.github.pathgao.s3gate.core.nav.LatLon(la, lo)),
                    i.getStringExtra("nav") == "amapsim")
            }
            "cruise" -> io.github.pathgao.s3gate.phone.PhoneHub.startCruise() }
        if (i.getStringExtra("note") == "wechat") {
            io.github.pathgao.s3gate.phone.PhoneHub.setNotes(true)
            io.github.pathgao.s3gate.phone.PhoneHub.onNote(io.github.pathgao.s3gate.core.phone.PhoneNote("com.tencent.mm", "骑行群（3 条）",
                "老王：周六早上七点西湖边集合，记得带头盔和尾灯，路线发群里了", GateHub.now()))
        }
        // G16：`--es share "<分享文字>"` 等同于从高德分享到本 App（release 包走 MainActivity 的 ACTION_SEND）
        i.getStringExtra("share")?.let { t -> io.github.pathgao.s3gate.nav.RoutePlanHub.importShare(t); nav.go(Tab.ROUTES); nav.open(Page.RoutePlan) }
        if (i.hasExtra("dumplog")) GateHub.dumpLog()
        i.getStringExtra("tap")?.let { io.github.pathgao.s3gate.gate.DebugGate.tapOnDevice(it, GateHub.dispatcher) }
        // 直接进某个二级页
        if (i.hasExtra("page")) nav.stack.clear()
        when (i.getStringExtra("page")) {
            "dials" -> nav.open(Page.Dials); "settings" -> nav.open(Page.Settings); "rider" -> nav.open(Page.Rider); "log" -> nav.open(Page.ProtoLog); "about" -> nav.open(Page.About)
            "sensors" -> nav.open(Page.Sensors); "recording" -> nav.open(Page.Recording); "latest" -> openLatest = true
            "phone" -> nav.open(Page.Phone); "dialmanage" -> nav.open(Page.DialManage)
            "navmap" -> { nav.go(Tab.ROUTES); nav.open(Page.NavMap) }
            "plan" -> { io.github.pathgao.s3gate.nav.RoutePlanHub.open(null); nav.go(Tab.ROUTES); nav.open(Page.RoutePlan) }
            "navsettings" -> { nav.go(Tab.ROUTES); nav.open(Page.NavSettings) }
            else -> io.github.pathgao.s3gate.flavor.Flavor.page(i.getStringExtra("page"))?.let(nav::open)
        }
    }

    /** 这个模式在编号顺序里的第一个主表盘（固件序号） */
    private fun firstDial(m: Mode) = io.github.pathgao.s3gate.gate.DialCatalog.of(m).firstOrNull()?.index ?: 0
}
