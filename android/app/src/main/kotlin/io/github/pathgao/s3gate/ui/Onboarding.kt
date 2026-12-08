package io.github.pathgao.s3gate.ui

import android.Manifest
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.PowerManager
import android.provider.Settings
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.slideOutHorizontally
import androidx.compose.animation.togetherWith
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.requiredSize
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.pathgao.s3gate.R
import io.github.pathgao.s3gate.core.gate.link.Phase
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.gate.DebugGate
import io.github.pathgao.s3gate.gate.GateHub
import io.github.pathgao.s3gate.ui.components.ActionButton
import io.github.pathgao.s3gate.ui.components.Banner
import io.github.pathgao.s3gate.ui.components.BannerKind
import io.github.pathgao.s3gate.ui.components.ButtonKind
import io.github.pathgao.s3gate.ui.components.ButtonSize
import io.github.pathgao.s3gate.ui.components.ProgressRing
import io.github.pathgao.s3gate.ui.components.StatusBadge
import io.github.pathgao.s3gate.ui.components.Tone

/**
 * 新手引导（android/DESIGN.md「新手引导」）。第一次打开 App 时整屏显示，一步只讲一件事：
 * 欢迎 → 蓝牙 → 定位 → 通知 → 电池不限制 → 配对仪表 → 选车型 → 怎么开始导航。
 * 每步一个实心主按钮 + 一个描边次按钮（稍后 / 跳过），右上角随时「跳过引导」。看完或跳过记在 SharedPreferences，
 * 「仪表 → 更多设置 → 重新看新手引导」和「关于与诊断」能再打开。
 */
object Onboarding {
    private const val PREFS = "ui"
    private const val KEY_DONE = "onboarding_done"

    /** null = 还没读偏好 */
    var showing by mutableStateOf<Boolean?>(null)
        private set
    /** 打开时从哪一步开始（debug 启动参数用） */
    var startStep by mutableIntStateOf(0)
    /** debug 包带了截图参数启动时，这一次不自动弹引导（不写偏好） */
    var suppressed = false

    fun init(c: Context) {
        if (showing == null) showing = !suppressed && !c.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getBoolean(KEY_DONE, false)
    }

    fun open(step: Int = 0) { startStep = step; showing = true }

    fun finish(c: Context) {
        c.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putBoolean(KEY_DONE, true).apply()
        showing = false
    }
}

enum class OnbStep { WELCOME, BLUETOOTH, LOCATION, NOTIFY, BATTERY, PAIR, MODE, NAV }

private fun granted(c: Context, vararg p: String) = p.all { c.checkSelfPermission(it) == PackageManager.PERMISSION_GRANTED }

private fun btPerms() = if (Build.VERSION.SDK_INT >= 31) arrayOf(Manifest.permission.BLUETOOTH_CONNECT, Manifest.permission.BLUETOOTH_SCAN) else emptyArray()
private val locPerms = arrayOf(Manifest.permission.ACCESS_FINE_LOCATION, Manifest.permission.ACCESS_COARSE_LOCATION)
private fun notifyPerms() = if (Build.VERSION.SDK_INT >= 33) arrayOf(Manifest.permission.POST_NOTIFICATIONS) else emptyArray()
private fun batteryFree(c: Context) = (c.getSystemService(Context.POWER_SERVICE) as PowerManager).isIgnoringBatteryOptimizations(c.packageName)

/** 回到前台时 +1：从系统设置回来后重新查权限和电池状态 */
@Composable
private fun resumeTick(): Int {
    var tick by remember { mutableIntStateOf(0) }
    val owner = LocalLifecycleOwner.current
    DisposableEffect(owner) {
        val o = LifecycleEventObserver { _, e -> if (e == Lifecycle.Event.ON_RESUME) tick++ }
        owner.lifecycle.addObserver(o)
        onDispose { owner.lifecycle.removeObserver(o) }
    }
    return tick
}

@Composable
fun OnboardingFlow(nav: Nav) {
    val ctx = LocalContext.current
    var i by rememberSaveable { mutableIntStateOf(Onboarding.startStep.coerceIn(0, OnbStep.entries.size - 1)) }
    val step = OnbStep.entries[i]
    val finish: () -> Unit = { Onboarding.finish(ctx) }
    // 没连上仪表时跳过「选车型」（选不了），直接讲导航
    val next: () -> Unit = {
        if (i >= OnbStep.entries.size - 1) finish()
        else { i++; if (OnbStep.entries[i] == OnbStep.MODE && GateHub.state.value.phase != Phase.READY) i++ }
    }
    BackHandler(i > 0) { i--; if (OnbStep.entries[i] == OnbStep.MODE && GateHub.state.value.phase != Phase.READY && i > 0) i-- }

    Column(Modifier.fillMaxSize().background(or.bg).statusBarsPadding().navigationBarsPadding()) {
        StatusBarIcons(darkIcons = !or.dark)
        // 顶部：进度 + 跳过引导
        Row(Modifier.fillMaxWidth().height(64.dp).padding(horizontal = 20.dp), verticalAlignment = Alignment.CenterVertically) {
            if (step != OnbStep.WELCOME) {
                StepDots(i, OnbStep.entries.size, Modifier.weight(1f))
                ActionButton("跳过引导", finish, kind = ButtonKind.OUTLINE, size = ButtonSize.SMALL)
            }
        }
        AnimatedContent(step, Modifier.weight(1f), label = "step", transitionSpec = {
            val dir = if (targetState.ordinal > initialState.ordinal) 1 else -1
            (slideInHorizontally(tween(260)) { it / 6 * dir } + fadeIn(tween(260))) togetherWith (slideOutHorizontally(tween(200)) { -it / 6 * dir } + fadeOut(tween(160)))
        }) { s ->
            when (s) {
                OnbStep.WELCOME -> Welcome(next, finish)
                OnbStep.BLUETOOTH -> PermissionStep(OnbStep.BLUETOOTH, OrIcons.Bluetooth, "允许连接附近的设备",
                    "手机要用蓝牙找到并连上仪表，这是 App 能用的前提。", btPerms(), "允许蓝牙", next)
                OnbStep.LOCATION -> PermissionStep(OnbStep.LOCATION, OrIcons.Location, "允许使用位置",
                    "导航、仪表上的车速和海拔、记录轨迹都要用手机定位。不给也能连仪表，这些功能显示「--」。", locPerms, "允许定位", next)
                OnbStep.NOTIFY -> PermissionStep(OnbStep.NOTIFY, OrIcons.Notify, "允许发通知",
                    "后台保持和仪表连接时，系统要求 App 在通知栏留一条常驻通知。", notifyPerms(), "允许通知", next)
                OnbStep.BATTERY -> BatteryStep(next)
                OnbStep.PAIR -> PairStep(next)
                OnbStep.MODE -> ModeStep(next)
                OnbStep.NAV -> NavStep(finish) { finish(); nav.go(Tab.ROUTES) }
            }
        }
    }
}

/** 一步的骨架：上面插图 + 标题 + 一句话（可加内容），底部主按钮 + 次按钮 */
@Composable
private fun StepPage(
    art: @Composable () -> Unit, title: String, body: String,
    primary: @Composable () -> Unit, secondary: (@Composable () -> Unit)? = null,
    extra: @Composable ColumnScope.() -> Unit = {},
) {
    Column(Modifier.fillMaxSize().padding(horizontal = 24.dp)) {
        // 内容在剩余高度里竖直居中，放不下时可以滚
        BoxWithConstraints(Modifier.weight(1f)) {
        Column(Modifier.fillMaxWidth().heightIn(min = maxHeight).verticalScroll(rememberScrollState()).padding(vertical = 16.dp),
            horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.Center) {
            art()
            Spacer(Modifier.height(28.dp))
            Text(title, style = MaterialTheme.typography.headlineSmall.copy(fontSize = 24.sp, lineHeight = 32.sp), color = or.ink, textAlign = TextAlign.Center)
            Spacer(Modifier.height(12.dp))
            Text(body, style = MaterialTheme.typography.bodyLarge.copy(lineHeight = 26.sp), color = or.ink2, textAlign = TextAlign.Center)
            Spacer(Modifier.height(24.dp))
            extra()
        }
        }
        Column(Modifier.fillMaxWidth().padding(top = 12.dp, bottom = 20.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            primary()
            secondary?.invoke()
        }
    }
}

@Composable
private fun StepIcon(icon: ImageVector, done: Boolean = false) {
    Box(Modifier.size(112.dp).clip(CircleShape).background(if (done) or.okSoft else or.brandSoft), Alignment.Center) {
        Icon(if (done) OrIcons.Ok else icon, null, Modifier.size(52.dp), tint = if (done) or.ok else or.brandText)
    }
}

@Composable
private fun StepDots(i: Int, n: Int, modifier: Modifier) {
    Row(modifier, verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        repeat(n) { k ->
            Box(Modifier.height(6.dp).width(if (k == i) 20.dp else 6.dp).clip(CircleShape).background(if (k <= i) or.brand else or.surface2))
        }
        Text("${i + 1}/$n", Modifier.padding(start = 6.dp), fontSize = 13.sp, color = or.ink2)
    }
}

@Composable
private fun Welcome(next: () -> Unit, skip: () -> Unit) = StepPage(
    art = {
        // App 图标：黑底圆 + 三条旋臂（和仪表开机标志一致）
        Box(Modifier.padding(top = 24.dp).size(148.dp).clip(CircleShape).background(Color.Black)
            .then(if (or.dark) Modifier.border(1.dp, or.line, CircleShape) else Modifier), Alignment.Center) {
            Image(painterResource(R.drawable.ic_launcher_foreground), null, Modifier.requiredSize(222.dp))
        }
    },
    title = "让手机和仪表一起工作",
    body = "连上仪表后，手机把导航、来电、音乐和时间推到仪表上，也会记下每一次出行。接下来一分钟带你设置好。",
    primary = { ActionButton("开始设置", next, Modifier.fillMaxWidth(), large = true) },
    secondary = { ActionButton("跳过，直接进入", skip, Modifier.fillMaxWidth(), kind = ButtonKind.OUTLINE, large = true) },
)

@Composable
private fun PermissionStep(s: OnbStep, icon: ImageVector, title: String, why: String, perms: Array<String>, ask: String, next: () -> Unit) {
    val ctx = LocalContext.current
    val tick = resumeTick()
    var ok by remember(tick) { mutableStateOf(granted(ctx, *perms)) }
    var denied by remember { mutableStateOf(false) }
    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
        ok = granted(ctx, *perms)
        if (ok) next() else denied = true
    }
    StepPage(
        art = { StepIcon(icon, ok) }, title = title, body = why,
        primary = {
            if (ok) ActionButton("下一步", next, Modifier.fillMaxWidth(), large = true)
            else if (denied) ActionButton("去系统设置打开", {
                ctx.startActivity(Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.fromParts("package", ctx.packageName, null)))
            }, Modifier.fillMaxWidth(), icon = OrIcons.Gear, large = true)
            else ActionButton(ask, { launcher.launch(perms) }, Modifier.fillMaxWidth(), large = true)
        },
        secondary = if (ok) null else ({ ActionButton("稍后", next, Modifier.fillMaxWidth(), kind = ButtonKind.OUTLINE, large = true) }),
    ) {
        when {
            ok -> StatusBadge("已允许", Tone.OK, icon = OrIcons.Check)
            denied -> Banner("没有允许。可以在系统设置里打开，也可以先跳过", BannerKind.WARN)
        }
        if (s == OnbStep.LOCATION && !ok) Text("只在导航、记录和连着仪表时用", fontSize = 13.sp, color = or.ink2)
    }
}

@Composable
private fun BatteryStep(next: () -> Unit) {
    val ctx = LocalContext.current
    val tick = resumeTick()
    val ok = remember(tick) { batteryFree(ctx) }
    StepPage(
        art = { StepIcon(OrIcons.BatteryBolt, ok) },
        title = "电池设为「不限制」",
        body = "手机省电时会掐断后台的 App。设为不限制，锁屏骑行时仪表才不会断开。",
        primary = {
            if (ok) ActionButton("下一步", next, Modifier.fillMaxWidth(), large = true)
            else ActionButton("设为不限制", {
                val direct = Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, Uri.parse("package:${ctx.packageName}"))
                runCatching { ctx.startActivity(direct) }.onFailure { runCatching { ctx.startActivity(Intent(Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS)) } }
            }, Modifier.fillMaxWidth(), large = true)
        },
        secondary = if (ok) null else ({ ActionButton("稍后", next, Modifier.fillMaxWidth(), kind = ButtonKind.OUTLINE, large = true) }),
    ) {
        if (ok) StatusBadge("已设为不限制", Tone.OK, icon = OrIcons.Check)
        else Text("部分手机还要在系统设置里允许「自启动」", fontSize = 13.sp, color = or.ink2, textAlign = TextAlign.Center)
    }
}

@Composable
private fun PairStep(next: () -> Unit) {
    val g by GateHub.state.collectAsStateWithLifecycle()
    val bound by GateHub.bound.collectAsStateWithLifecycle()
    val fake by GateHub.fake.collectAsStateWithLifecycle()
    val f = rememberGateFinder()
    val have = bound != null || fake
    // 引导里已经有选车型这一步，握手完成后不再弹「首次设置」页
    LaunchedEffect(g.phase) { if (g.phase == Phase.READY || g.phase == Phase.LEGACY) GateHub.setupShown() }
    StepPage(
        art = { StatusDial(if (have) g else null, if (have) g.mode?.let { m -> g.dials?.getOrNull(m.ordinal)?.let { io.github.pathgao.s3gate.gate.DialCatalog.find(m, it) } } else null, 148.dp) },
        title = if (have) "仪表已配对" else "配对你的仪表",
        body = if (have) "以后打开 App 会自动连上这台仪表。"
        else when (f.step) {
            FindStep.SEARCHING -> "在系统弹出的列表里点你的仪表。"
            FindStep.FAILED -> (f.why ?: "--") + "。仪表要开机、屏幕亮着、离手机 1 米以内。"
            FindStep.NO_PERMISSION -> "没有「附近的设备」权限，手机连不上仪表。"
            else -> "仪表开机，放在手机旁边。点下面的按钮，系统会列出附近的仪表让你选。"
        },
        primary = { if (have) ActionButton("下一步", next, Modifier.fillMaxWidth(), large = true) else FindGateButton(f) },
        secondary = if (have) null else ({ ActionButton("稍后再配对", next, Modifier.fillMaxWidth(), kind = ButtonKind.OUTLINE, large = true) }),
    ) {
        if (have) {
            Text(g.deviceName ?: bound?.name ?: bound?.address ?: "--", style = MaterialTheme.typography.titleMedium, color = or.ink)
            Spacer(Modifier.height(8.dp))
            LinkBadge(g)
        } else if (DebugGate.available) ActionButton("用假仪表试试（debug）", { GateHub.startFake() }, kind = ButtonKind.TONAL, size = ButtonSize.SMALL)
    }
}

private fun modeLine(m: Mode) = when (m) {
    Mode.MOTO -> "转向导航、来电、天气、音乐"
    Mode.CAR -> "车速、导航；以后接 OBD 看车况"
    Mode.BIKE -> "速度踏频、心率、功率传感器"
}

@Composable
private fun ModeStep(next: () -> Unit) {
    val g by GateHub.state.collectAsStateWithLifecycle()
    val ready = g.phase == Phase.READY
    StepPage(
        art = { StepIcon(g.mode?.let(ModeIcons::of) ?: OrIcons.Device) },
        title = "这台仪表装在什么车上",
        body = "仪表按车型换表盘和数据，以后随时能改。",
        primary = { ActionButton("下一步", next, Modifier.fillMaxWidth(), large = true) },
        secondary = if (g.mode != null) null else ({ ActionButton("稍后再选", next, Modifier.fillMaxWidth(), kind = ButtonKind.OUTLINE, large = true) }),
    ) {
        if (!ready) {
            Banner(if (g.phase == Phase.LEGACY) "仪表固件太旧，请在仪表菜单里选车型" else "连上仪表后才能选。也可以在仪表上长按表盘进菜单选", BannerKind.INFO)
            Spacer(Modifier.height(12.dp))
        }
        Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Mode.entries.forEach { m ->
                val on = g.mode == m
                val pending = g.pendingMode == m
                val enabled = ready && g.pendingMode == null
                val shape = RoundedCornerShape(or.radius + 4.dp)
                Row(Modifier.fillMaxWidth().heightIn(min = 72.dp).alpha(if (enabled || on) 1f else .55f).clip(shape).background(if (on) or.brandSoft else or.block)
                    .border(if (on) 2.dp else 1.5.dp, if (on) or.brand else or.outline, shape)
                    .clickable(enabled = enabled && !on) { GateHub.requestMode(m) }.padding(horizontal = 16.dp, vertical = 12.dp),
                    verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(14.dp)) {
                    Icon(ModeIcons.of(m), null, Modifier.size(28.dp), tint = if (on) or.brandText else if (enabled) or.ink else or.ink2)
                    Column(Modifier.weight(1f)) {
                        Text(m.label, fontSize = 17.sp, fontWeight = FontWeight.Bold, color = if (enabled || on) or.ink else or.ink2)
                        Text(modeLine(m), fontSize = 13.sp, color = or.ink2)
                    }
                    when {
                        pending -> ProgressRing(null, size = 22.dp, stroke = 2.dp)
                        on -> Icon(OrIcons.Ok, "已选", Modifier.size(24.dp), tint = or.brand)
                        else -> Box(Modifier.size(22.dp).border(2.dp, if (enabled) or.outline else or.line, CircleShape))
                    }
                }
            }
        }
    }
}

@Composable
private fun NavStep(done: () -> Unit, toRoutes: () -> Unit) = StepPage(
    art = { StepIcon(OrIcons.Navigation) },
    title = "开始导航只要三下",
    body = "没连仪表也能先导航，连上后自动把转向发给仪表。",
    primary = { ActionButton("完成，进入 App", done, Modifier.fillMaxWidth(), large = true) },
    secondary = { ActionButton("去路线页试试", toRoutes, Modifier.fillMaxWidth(), icon = OrIcons.Route, kind = ButtonKind.OUTLINE, large = true) },
) {
    Column(Modifier.fillMaxWidth().clip(RoundedCornerShape(or.radius + 4.dp)).background(or.block).padding(horizontal = 16.dp, vertical = 8.dp)) {
        listOf(
            "点底部的「路线」" to "第二个标签",
            "搜目的地，点搜到的地点" to "自动算好路线，点「开始导航」；也可以点「模拟」先在家里试",
            "看仪表" to "转向箭头、距离和剩余时间都在仪表上",
        ).forEachIndexed { k, (a, b) ->
            Row(Modifier.fillMaxWidth().padding(vertical = 10.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(14.dp)) {
                Box(Modifier.size(32.dp).clip(CircleShape).background(or.brandSoft), Alignment.Center) {
                    Text("${k + 1}", fontSize = 15.sp, fontWeight = FontWeight.Bold, color = or.brandText)
                }
                Column(Modifier.weight(1f)) {
                    Text(a, fontSize = 16.sp, fontWeight = FontWeight.SemiBold, color = or.ink)
                    Text(b, fontSize = 13.sp, color = or.ink2)
                }
            }
        }
    }
}
