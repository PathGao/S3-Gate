package io.github.pathgao.s3gate.ui

import android.util.Log
import androidx.compose.foundation.background
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.systemBarsPadding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.amap.api.navi.AMapNaviView
import com.amap.api.navi.AMapNaviViewListener
import com.amap.api.navi.AMapNaviViewOptions
import com.amap.api.navi.AmapPageType
import com.amap.api.navi.enums.MapStyle
import io.github.pathgao.s3gate.nav.NavVoice
import io.github.pathgao.s3gate.phone.PhoneHub
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.font.FontWeight

/**
 * 全屏图形导航页：高德导航 SDK 自带的导航视图（AMapNaviView）嵌进 Compose。
 *
 * 和仪表投屏共存：AMapNaviView 只是 AMapNavi 单例的又一个监听者（onCreate 里 addAMapNaviListener，onDestroy 里 remove），
 * 不算路、不 startNavi；仪表那张地图是 VirtualDisplayAmap 自己的 TextureMapView，两张地图各是各的 AMap 实例。
 * AMapNaviView 销毁时只会放掉它占的定位引用计数（releaseLocManager 只改一个标志，导航照常走），所以退出这页导航不停（jar 反编译核对）。
 *
 * 信息条（下一转向、距离、路名、剩余里程时间、车道、路口放大图、电子眼、限速）全用 SDK 自带的；我们只加底部一行 64 圆按钮和仪表连接小条，
 * 浮层颜色跟着地图日夜走（oil-ui 评审 V2 V10 V13）。SDK 的设置面板、路线偏好面板、刷新按钮关掉
 * （它们会自己改播报模式、自己重新算路，和 App 的设置打架）。SDK 底栏的「退出」按 App 的结束导航走。
 * 屏幕常亮挂在这页的 View 上：只有这页在前台时生效，返回文字卡片或切到后台就没了。
 */
@Composable
fun NavMapScreen(nav: Nav) {
    val n by PhoneHub.nav.collectAsStateWithLifecycle()
    val phone by PhoneHub.phone.collectAsStateWithLifecycle()
    val voice by NavVoice.ui.collectAsStateWithLifecycle()
    // 导航结束（到达、在别处点了结束、巡航自动退出）就回文字卡片
    LaunchedEffect(n.engine) { if (!PhoneHub.mapEngine(n.engine)) nav.back() }
    if (!PhoneHub.mapEngine(n.engine)) return

    val night = isSystemInDarkTheme() || (phone.night && phone.nightNow == true)
    val cruise = n.engine == PhoneHub.ENGINE_CRUISE
    var overview by remember { mutableStateOf(false) }
    val ctx = androidx.compose.ui.platform.LocalContext.current
    val owner = LocalLifecycleOwner.current
    // 视图跟着这页走：进页建（onCreate），离开页销毁（onDestroy）；中间按 Activity 的 resume / pause 转发
    val view = remember {
        AMapNaviView(ctx, options(night, cruise)).also { v ->
            v.onCreate(null)
            // 巡航刚开、高德还没回定位时，SDK 的相机停在默认城市：先挪到手机最近一次定位
            if (cruise) PhoneHub.lastFix()?.let { p ->
                val (la, lo) = io.github.pathgao.s3gate.core.geo.Gcj.fromWgs(p.lat, p.lon)
                runCatching { v.map.moveCamera(com.amap.api.maps.CameraUpdateFactory.newLatLngZoom(com.amap.api.maps.model.LatLng(la, lo), 17f)) }
            }
            v.setAMapNaviViewListener(listener(nav) { overview = it })
            Log.i(TAG, "导航地图页：建好")
        }
    }

    // 地图让开状态栏和底部手势条：SDK 的转向条、底栏不压系统图标
    Box(Modifier.fillMaxSize().background(if (night) NIGHT_BAR else or.bg).systemBarsPadding()) {
        AndroidView(factory = { view }, modifier = Modifier.fillMaxSize())

        // 先声明的后释放：销毁放在前面，离开页面时先 onPause 再 onDestroy
        DisposableEffect(Unit) {
            onDispose {
                view.onDestroy()
                Log.i(TAG, "导航地图页：销毁")
            }
        }
        DisposableEffect(owner) {
            var resumed = false
            fun resume() { if (!resumed) { resumed = true; view.onResume(); view.keepScreenOn = true; Log.i(TAG, "导航地图页：前台，屏幕常亮") } }
            fun pause() { if (resumed) { resumed = false; view.onPause(); view.keepScreenOn = false; Log.i(TAG, "导航地图页：不在前台，屏幕常亮关") } }
            if (owner.lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED)) resume()
            val obs = LifecycleEventObserver { _, e ->
                when (e) {
                    Lifecycle.Event.ON_RESUME -> resume()
                    Lifecycle.Event.ON_PAUSE -> pause()
                    else -> {}
                }
            }
            owner.lifecycle.addObserver(obs)
            onDispose {
                owner.lifecycle.removeObserver(obs)
                pause()
            }
        }
        // 日夜跟着变：系统深色，或者手机服务里「按日出日落切日夜」判成夜间
        var applied by remember { mutableStateOf(night to cruise) }
        LaunchedEffect(night, cruise) {
            if ((night to cruise) == applied) return@LaunchedEffect
            applied = night to cruise
            runCatching { view.viewOptions = options(night, cruise) }
            Log.i(TAG, "导航地图页：换${if (night) "夜间" else "白天"}地图${if (cruise) "（巡航）" else ""}")
        }

        // 浮层跟着地图深浅走（V2）：夜间地图上用深色底、浅色图标，白天保持浅色。浮层里的颜色全从这一套取
        GateTheme(dark = night) { Box(Modifier.fillMaxSize()) {
            // 仪表连接小条（V13）：断开时在转向条下方，重连后 2 秒「已重连」
            val g by io.github.pathgao.s3gate.gate.GateHub.state.collectAsStateWithLifecycle()
            val bound by io.github.pathgao.s3gate.gate.GateHub.bound.collectAsStateWithLifecycle()
            val fake by io.github.pathgao.s3gate.gate.GateHub.fake.collectAsStateWithLifecycle()
            val chip = remember { io.github.pathgao.s3gate.core.nav.LinkChip() }
            var shown by remember { mutableStateOf<io.github.pathgao.s3gate.core.nav.LinkChip.Show?>(null) }
            val paired = bound != null || fake
            LaunchedEffect(paired, g.connected) {
                shown = chip.on(paired, g.connected, android.os.SystemClock.elapsedRealtime())
                if (shown == io.github.pathgao.s3gate.core.nav.LinkChip.Show.BACK) {
                    kotlinx.coroutines.delay(io.github.pathgao.s3gate.core.nav.LinkChip.OK_MS)
                    shown = chip.on(paired, g.connected, android.os.SystemClock.elapsedRealtime())
                }
            }
            shown?.let { sh ->
                val lost = sh == io.github.pathgao.s3gate.core.nav.LinkChip.Show.LOST
                Row(Modifier.align(Alignment.TopCenter).padding(top = if (cruise) 16.dp else 150.dp)
                    .background(if (lost) or.warn else or.okSoft, RoundedCornerShape(50)).padding(horizontal = 16.dp, vertical = 8.dp),
                    verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    androidx.compose.material3.Icon(if (lost) OrIcons.SyncProblem else OrIcons.Ok, null, Modifier.size(18.dp), tint = if (lost) or.onWarn else or.ok)
                    Text(sh.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold, color = if (lost) or.onWarn else or.ink, maxLines = 1)
                }
            }

            // 底部一行（V10）：返回、全览、静音、模拟暂停、模拟车速都是 64 圆 + 下方小字，间距 12；放在 SDK 底栏上面，
            // 不挡上方的转向条、车道、放大图，也不挡 SDK 要求露出的左下角地图标识。巡航的结束在这一行下面，按住 1 秒（V1）
            val panel = if (night) or.block.copy(alpha = 0.85f) else or.bg.copy(alpha = 0.92f)
            Column(Modifier.align(Alignment.BottomCenter).padding(start = 12.dp, end = 12.dp, bottom = if (cruise) 40.dp else 116.dp),
                verticalArrangement = Arrangement.spacedBy(16.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                Row(Modifier.background(panel, RoundedCornerShape(or.radius + 8.dp)).padding(horizontal = 10.dp, vertical = 8.dp),
                    horizontalArrangement = Arrangement.spacedBy(12.dp), verticalAlignment = Alignment.Top) {
                    MapButton("返回", { nav.back() }, icon = OrIcons.Back)
                    if (!cruise) MapButton(if (overview) "跟随" else "全览", {
                        if (overview) view.recoverLockMode() else view.displayOverview()
                        overview = !overview
                    }, icon = if (overview) OrIcons.Navigation else OrIcons.Map)
                    if (voice.engine != NavVoice.Engine.OFF) MapButton(if (voice.muted) "取消静音" else "静音", { NavVoice.setMuted(!voice.muted) },
                        icon = OrIcons.Sound, on = voice.muted)
                    if (n.engine == PhoneHub.ENGINE_AMAP_SIM) {
                        MapButton(if (n.simPaused) "继续" else "暂停", { PhoneHub.simPause(!n.simPaused) }, icon = if (n.simPaused) OrIcons.Play else OrIcons.Pause)
                        // 车速一个按钮按 20→40→60→100 循环（V10、V12），圆里是当前车速
                        MapButton("km/h", { PhoneHub.simSpeed(io.github.pathgao.s3gate.core.nav.SimSpeed.next(n.simKmh)) }, text = if (n.simKmh > 0) "${n.simKmh}" else "--",
                            desc = "模拟车速 ${n.simKmh} 公里每小时，点一下换下一档")
                    }
                }
                if (cruise) io.github.pathgao.s3gate.ui.components.HoldButton("按住结束巡航", { PhoneHub.stopNav() }, Modifier.fillMaxWidth())
            }
        } }
    }
}

/** 地图页底部一行的一个按钮：64 圆（图标或数字）+ 下方小字。[on] 为真时实心（如静音中） */
@Composable
private fun MapButton(label: String, onClick: () -> Unit, icon: androidx.compose.ui.graphics.vector.ImageVector? = null, text: String? = null,
                      on: Boolean = false, desc: String = label) {
    Column(horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Box(Modifier.size(Dims.drive).clip(CircleShape).background(if (on) or.brand else or.brandSoft)
            .clickable(onClickLabel = desc, onClick = onClick), Alignment.Center) {
            val fg = if (on) or.onBrand else or.brandText
            icon?.let { androidx.compose.material3.Icon(it, desc, Modifier.size(28.dp), tint = fg) }
            text?.let { Text(it, style = Numeric, fontSize = 22.sp, color = fg, maxLines = 1) }
        }
        Text(label, fontSize = 12.sp, color = or.ink, maxLines = 1)
    }
}

/** [cruise]：巡航没有路线，SDK 的转向条、底栏会留着上一次导航的旧数据，整套 SDK 界面关掉，只留地图、车标和电子眼 */
private fun options(night: Boolean, cruise: Boolean) = AMapNaviViewOptions().apply {
    isLayoutVisible = !cruise
    setSettingMenuEnabled(false)
    setShowSettingsPanel(false)
    setShowRouteStrategyPreferencePanel(false)
    setRefreshButtonEnabled(false)
    setBroadcastModeEnabled(false)
    setRouteListButtonShow(false)
    setNaviStatusBarEnabled(false)
    setShowNaviPopTips(false)
    // 导航语音归 App 的 NavVoice 管：退出这页不许 SDK 停播报
    isStopTtsWhenNaviExit = false
    isLaneInfoShow = true
    isRealCrossDisplayShow = true
    setModeCrossDisplayShow(true)
    isCameraBubbleShow = true
    isAutoLockCar = true
    setLockMapDelayed(8_000L)
    isAutoDrawRoute = true
    isTrafficLine = true
    setCompassEnabled(false)
    setMapStyle(if (night) MapStyle.NIGHT else MapStyle.DAY, null)
}

private fun listener(nav: Nav, overview: (Boolean) -> Unit) = object : AMapNaviViewListener {
    // SDK 底栏的「退出」先回调这里：返回 false 让 SDK 自己弹确认，用户确认后走 onNaviCancel
    override fun onNaviBackClick(): Boolean { Log.i(TAG, "导航地图页：点了 SDK 的退出"); return false }
    // 用户确认退出：等于文字卡片的「结束导航」
    override fun onNaviCancel() { Log.i(TAG, "导航地图页：SDK 确认退出，结束导航"); PhoneHub.stopNav() }
    override fun onLockMap(locked: Boolean) { if (locked) overview(false) }
    override fun onScanViewButtonClick() { overview(true) }
    override fun onNaviSetting() {}
    override fun onNaviMapMode(mode: Int) {}
    override fun onNaviTurnClick() {}
    override fun onNextRoadClick() {}
    override fun onNaviViewLoaded() { Log.i(TAG, "导航地图页：SDK 视图加载完") }
    override fun onMapTypeChanged(t: Int) {}
    override fun onNaviViewShowMode(m: Int) {}
    override fun onStopSpeaking() {}
    override fun onViewTypeChanged(t: AmapPageType?) {}
    override fun onAMapNaviViewExit() {}
    override fun onStrategyChanged(s: Int) {}
    override fun onBroadcastModeChanged(m: Int) {}
    override fun onDayAndNightModeChanged(m: Int) {}
    override fun onScaleAutoChanged(b: Boolean) {}
    override fun onListenToVoiceDuringCallChanged(b: Boolean) {}
    override fun onControlMusicVolumeModeChanged(m: Int) {}
    override fun onEagleChanged(b: Boolean) {}
    override fun onNaviRouteHighlightChange(id: Long, i: Int) {}
}

private const val TAG = "S3GateNavMap"
/** 夜间地图时状态栏、手势条那两条的底色（接近高德夜间地图的底色） */
private val NIGHT_BAR = androidx.compose.ui.graphics.Color(0xFF1A2230)
