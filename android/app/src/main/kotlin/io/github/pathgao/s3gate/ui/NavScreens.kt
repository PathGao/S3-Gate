package io.github.pathgao.s3gate.ui

import android.Manifest
import android.content.Intent
import android.provider.Settings
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.pathgao.s3gate.core.gate.proto.MotoNav
import io.github.pathgao.s3gate.gate.GateHub
import io.github.pathgao.s3gate.nav.Amap
import io.github.pathgao.s3gate.nav.RoutePlanHub
import io.github.pathgao.s3gate.phone.NoteListener
import io.github.pathgao.s3gate.phone.PhoneHub
import io.github.pathgao.s3gate.phone.WeatherFeed
import io.github.pathgao.s3gate.ui.components.ActionButton
import io.github.pathgao.s3gate.ui.components.Banner
import io.github.pathgao.s3gate.ui.components.BannerKind
import io.github.pathgao.s3gate.ui.components.ButtonKind
import io.github.pathgao.s3gate.ui.components.ListRow
import io.github.pathgao.s3gate.ui.components.Note
import io.github.pathgao.s3gate.ui.components.RowValue
import io.github.pathgao.s3gate.ui.components.SectionCard
import io.github.pathgao.s3gate.ui.components.StatusBadge
import io.github.pathgao.s3gate.ui.components.Tone

/**
 * S9 「路线」标签（B5，oil-ui 评审 V8 V9 V18 V19）：只留「去哪里」、最近去过、巡航；语音和仪表地图收进「导航设置」子页，演示路线在关于与诊断。
 * 没有地图 Key 时搜索、导航不出现，只写需要 Key 和填在哪
 */
@Composable
fun RoutesScreen(nav: Nav) = TabPage("路线") {
    val ctx = LocalContext.current
    val n by PhoneHub.nav.collectAsStateWithLifecycle()
    val g by GateHub.state.collectAsStateWithLifecycle()
    val voice by io.github.pathgao.s3gate.nav.NavVoice.ui.collectAsStateWithLifecycle()
    var agreed by remember { mutableStateOf(Amap.agreed(ctx)) }
    var q by rememberSaveable { mutableStateOf("") }
    // 导航中「去哪里」收成一行「改目的地」，点开才展开（V18）
    var change by rememberSaveable { mutableStateOf(false) }

    if (!g.connected) Banner("仪表没连上：导航照样算，连上后自动补发给仪表", BannerKind.INFO) {
        io.github.pathgao.s3gate.ui.components.BannerAction("查看仪表") { nav.go(Tab.DEVICE) }
    }

    if (n.engine != null) NavNow(n, nav)

    if (n.engine != null && !change && agreed && Amap.hasKey) SectionCard(null) {
        ListRow("改目的地", icon = OrIcons.Search, subtitle = "搜新的终点，进选路页", onClick = { change = true })
    } else SectionCard("去哪里") {
        when {
            !Amap.hasKey -> Note(Amap.NEED_KEY, icon = OrIcons.Key)
            !agreed -> {
                // 合规要求：同意前点名地图 SDK 和它的隐私政策（用户 2026-12-08 定，唯一保留品牌名的地方）
                Note("搜索、算路和底图用高德地图 SDK。高德会收集定位和设备信息用于导航服务，详见高德地图开放平台隐私政策")
                ActionButton("同意并继续", { Amap.agree(ctx); agreed = true; PhoneHub.amapAgreed() }, Modifier.fillMaxWidth(), icon = OrIcons.Check)
            }
            else -> {
                // 回车即搜，框尾的放大镜也能搜（V9：去掉单独的通栏「搜索」按钮）
                OutlinedTextField(q, { q = it }, Modifier.fillMaxWidth(), singleLine = true, label = { Text("搜地点") },
                    trailingIcon = {
                        if (n.searching) io.github.pathgao.s3gate.ui.components.ProgressRing(null, size = 22.dp, stroke = 2.dp)
                        else androidx.compose.material3.IconButton({ PhoneHub.search(q) }, enabled = q.isNotBlank()) { androidx.compose.material3.Icon(OrIcons.Search, "搜索") }
                    },
                    keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search), keyboardActions = KeyboardActions(onSearch = { PhoneHub.search(q) }))
                SearchResults(n) { p -> RoutePlanHub.open(p); nav.open(Page.RoutePlan) }
                ListRow("选路", icon = OrIcons.Route, subtitle = "多条路线对比、途经点、不走高速。地图 App 分享来的路线也在这里",
                    onClick = { RoutePlanHub.open(null); nav.open(Page.RoutePlan) })
            }
        }
    }

    // G7 最近去过：点一下带着终点进选路页。地点图标 + 地址或距离（V19）
    val plan by RoutePlanHub.ui.collectAsStateWithLifecycle()
    if (agreed && Amap.hasKey && plan.recents.isNotEmpty() && (n.engine == null || change)) SectionCard("最近去过") {
        plan.recents.take(5).forEach { r ->
            ListRow(r.name, icon = OrIcons.Flag, subtitle = placeLine(RoutePlanHub.away(r.lat, r.lon), r.address), onClick = {
                RoutePlanHub.open(io.github.pathgao.s3gate.nav.Place(r.name, r.address, io.github.pathgao.s3gate.core.nav.LatLon(r.lat, r.lon)))
                nav.open(Page.RoutePlan)
            })
        }
    }

    // G6 巡航
    if (agreed && Amap.hasKey && n.engine == null) CruiseCard()
    // 语音、仪表地图、底图收进子页，这里一行摘要（V18）
    SectionCard(null) {
        ListRow("导航设置", icon = OrIcons.Gear, subtitle = if (Amap.hasKey) "语音：${voiceSummary(voice)}" else "仪表地图开关",
            onClick = { nav.open(Page.NavSettings) })
    }
}

/** 搜索结果区（V8 搜不到、V4 搜索失败、V9 整行点）：[pick] 是点了某一行 */
@Composable
fun SearchResults(n: io.github.pathgao.s3gate.phone.NavUi, max: Int = 8, trailing: (@Composable androidx.compose.foundation.layout.RowScope.(io.github.pathgao.s3gate.nav.Place) -> Unit)? = null,
                  pick: (io.github.pathgao.s3gate.nav.Place) -> Unit) {
    n.searchFail?.let { f -> io.github.pathgao.s3gate.ui.components.ErrorBox(f, { n.searched?.let(PhoneHub::search) }, Modifier.padding(top = 8.dp)) }
    if (n.searchFail == null && !n.searching && n.searched != null && n.results.isEmpty())
        Note(io.github.pathgao.s3gate.core.route.RouteError.noResult(n.searched), icon = OrIcons.Search)
    n.results.take(max).forEach { p ->
        val tr: (@Composable androidx.compose.foundation.layout.RowScope.() -> Unit)? = trailing?.let { t -> { t(p) } }
        ListRow(p.name, icon = OrIcons.Flag, subtitle = placeLine(RoutePlanHub.away(p.gcj.lat, p.gcj.lon), p.address), chevron = trailing == null,
            onClick = { pick(p) }, trailing = tr)
    }
}

/** 地点副标题：「离你 3.2 km · 西湖区 南山路」，都没有时 null */
fun placeLine(away: String?, address: String?) = listOfNotNull(away, address).joinToString(" · ").ifEmpty { null }

/**
 * 导航卡片（V1 V5 V11）：第一层转向箭头 + 距离大字，第二层路名，第三层「03:19 到」大字 +「3.1 km · 6 分钟 · 3 灯」小字。
 * 没算出路线时换成失败态：一句原因 + 一个按钮 +「取消」，不显示暂停、车速、看地图。结束要按住 1 秒
 */
@Composable
private fun NavNow(n: io.github.pathgao.s3gate.phone.NavUi, nav: Nav) {
    val v = n.view
    val f = n.fail
    SectionCard(listOfNotNull(n.engine, n.dest).joinToString(" · ")) {
        if (f != null) {
            io.github.pathgao.s3gate.ui.components.ErrorBox(f, {
                // 路线页直接发起的：原样重试或换汽车；选路页发起的：用选路页选好的那条再开一次
                if (PhoneHub.canRetryHere) PhoneHub.retryNav(f.fix == io.github.pathgao.s3gate.core.route.RouteError.Fix.USE_CAR)
                else RoutePlanHub.go(n.engine == PhoneHub.ENGINE_AMAP_SIM)
            }, Modifier.padding(vertical = 8.dp))
            ActionButton("取消", { PhoneHub.stopNav() }, Modifier.fillMaxWidth().padding(bottom = 8.dp), kind = ButtonKind.OUTLINE)
            return@SectionCard
        }
        if (v.rerouting) Banner("重新规划路线中", BannerKind.ROAD)
        if (v.arrived) Banner("已到达", BannerKind.INFO)
        else if (v.active) {
            Row(Modifier.fillMaxWidth().padding(top = 8.dp), horizontalArrangement = Arrangement.spacedBy(14.dp), verticalAlignment = androidx.compose.ui.Alignment.CenterVertically) {
                TurnArrow(v.dir, 56.dp)
                androidx.compose.foundation.layout.Column {
                    Text(distText(v.distM), style = Numeric, fontSize = 40.sp, color = or.ink, maxLines = 1)
                    Text(dirText(v.dir), fontSize = 15.sp, color = or.ink2)
                }
            }
            v.road?.let { Text(it, Modifier.padding(top = 6.dp), fontSize = 18.sp, color = or.ink, maxLines = 1, overflow = androidx.compose.ui.text.style.TextOverflow.Ellipsis) }
            Row(Modifier.fillMaxWidth().padding(vertical = 10.dp), verticalAlignment = androidx.compose.ui.Alignment.Bottom, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                Text("%02d:%02d 到".format(v.etaHhmm / 100, v.etaHhmm % 100), style = Numeric, fontSize = 26.sp, color = or.brandText, maxLines = 1)
                Text("%.1f km · %d 分钟 · %d 灯".format(v.remainM / 1000f, (v.remainS + 59) / 60, v.lights), Modifier.padding(bottom = 3.dp),
                    fontSize = 15.sp, color = or.ink2, maxLines = 1)
            }
        }
        NavNowExtras(n)
        n.status?.let { Note(it) }
        // 图形导航页：地图导航、地图模拟、巡航才有（演示路线不走地图 SDK）。进出都不影响导航
        if (PhoneHub.mapEngine(n.engine)) ActionButton("看地图", { nav.open(Page.NavMap) }, Modifier.fillMaxWidth().padding(top = 8.dp).heightIn(min = Dims.drive),
            icon = OrIcons.Map, kind = ButtonKind.PRIMARY)
        // 和「看地图」隔开 16，按住 1 秒才结束（V1）
        io.github.pathgao.s3gate.ui.components.HoldButton(if (v.cruising) "按住结束巡航" else "按住结束导航", { PhoneHub.stopNav() },
            Modifier.fillMaxWidth().padding(top = 16.dp, bottom = 8.dp))
    }
}

/** 导航设置（V18，从路线页收进来）：导航语音、仪表地图开关、底图现状 */
@Composable
fun NavSettingsScreen(nav: Nav) = SubPage("导航设置", nav::back) {
    val n by PhoneHub.nav.collectAsStateWithLifecycle()
    val g by GateHub.state.collectAsStateWithLifecycle()
    if (Amap.hasKey) VoiceCard()
    GateMapCard(g)
    if (Amap.hasKey) n.mapStatus?.let { SectionCard("底图") { Note(it, icon = OrIcons.Map) } }
}

/** 关于与诊断：演示路线（V18 从路线页移来）。不要定位、不要 Key */
@Composable
fun DemoRouteCard() {
    val n by PhoneHub.nav.collectAsStateWithLifecycle()
    SectionCard("演示路线") {
        ListRow("西湖东岸 3.2 km", icon = OrIcons.Route, subtitle = "不用定位，模拟走一遍：转弯、掉头、车道、红绿灯、测速。在路线页看导航卡片", chevron = false) {
            ActionButton("试一下", { PhoneHub.startDemo() }, kind = ButtonKind.TONAL, size = io.github.pathgao.s3gate.ui.components.ButtonSize.SMALL, enabled = n.engine == null)
        }
    }
}

/** S18 手机服务（B5）：天气、来电、音乐、通知、日夜、底图的开关和权限状态 */
@Composable
fun PhoneServicesScreen(nav: Nav) {
    val ctx = LocalContext.current
    val p by PhoneHub.phone.collectAsStateWithLifecycle()
    val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { PhoneHub.permissionsChanged() }
    LaunchedEffect(Unit) { PhoneHub.permissionsChanged() }
    fun has(perm: String) = ctx.checkSelfPermission(perm) == android.content.pm.PackageManager.PERMISSION_GRANTED

    SubPage("手机服务", nav::back) {
        SectionCard("天气") {
            ListRow("推天气给仪表", icon = OrIcons.Sync, subtitle = "仪表滑到天气页时来要；连着时每 30 分钟更新") { Switch(p.weather, PhoneHub::setWeather) }
            // G10：主天气服务没 Key 或失败时用备用天气服务，再不行用 3 小时内的旧数据。界面不写服务商名字（V3）
            when {
                p.weather -> {
                    p.weatherStatus?.let { Note(it) }
                    ActionButton("现在更新", { PhoneHub.weatherNow() }, Modifier.fillMaxWidth(), icon = OrIcons.Sync, kind = ButtonKind.TONAL)
                }
            }
        }
        SectionCard("来电") {
            ListRow("来电显示在仪表上", icon = OrIcons.Phone, subtitle = "仪表上按住 0.2 秒接听") { Switch(p.calls, PhoneHub::setCalls) }
            val need = listOf(Manifest.permission.READ_PHONE_STATE, Manifest.permission.READ_CALL_LOG, Manifest.permission.READ_CONTACTS, Manifest.permission.ANSWER_PHONE_CALLS)
            if (p.calls && need.any { !has(it) }) {
                Note("要这些权限：电话（知道有来电）、通话记录（拿到号码）、通讯录（号码换成名字）、接听电话（仪表上按住接听）")
                ActionButton("授权", { ask.launch(need.toTypedArray()) }, Modifier.fillMaxWidth(), icon = OrIcons.Key, kind = ButtonKind.TONAL)
            }
            p.callStatus?.let { Note(it) }
        }
        SectionCard("音乐和通知") {
            ListRow("通知使用权", icon = OrIcons.Key, subtitle = "音乐控制和通知转发都要。只读标题和正文，不存") {
                if (p.listener) StatusBadge("已打开", Tone.OK) else StatusBadge("没打开", Tone.WARN)
            }
            if (!p.listener) ActionButton("去系统设置打开", { ctx.startActivity(Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS)) },
                Modifier.fillMaxWidth(), icon = OrIcons.Gear, kind = ButtonKind.TONAL)
            // 通知使用权没开时这两项不起作用：置灰、写为什么（V17）
            val on = p.listener
            ListRow("音乐", icon = OrIcons.Play, enabled = on, subtitle = if (!on) "先打开通知使用权" else p.musicNow?.let { m -> if (!m.have) "手机上没有在用的播放器" else listOfNotNull(m.title, m.artist).joinToString(" · ").ifEmpty { "有播放器" } }
                ?: "仪表音乐页显示歌名，能切歌、暂停") { Switch(p.music && on, PhoneHub::setMusic, enabled = on) }
            ListRow("转发通知", icon = OrIcons.Info, enabled = on, subtitle = if (!on) "先打开通知使用权" else "只转下面勾选的 App；同一个 App 3 秒内一条；导航快到路口时不弹") {
                Switch(p.notes && on, PhoneHub::setNotes, enabled = on)
            }
            p.noteStatus?.let { Note(it) }
        }
        if (p.notes && p.listener) SectionCard("转发哪些 App") {
            val apps = (p.seen.keys + p.allowed).sorted()
            if (apps.isEmpty()) Note("打开通知使用权后，收到过通知的 App 会出现在这里")
            apps.forEach { pkg ->
                ListRow(p.seen[pkg] ?: PhoneHub.label(pkg), subtitle = pkg, chevron = false) { Switch(pkg in p.allowed, { PhoneHub.allow(pkg, it) }) }
            }
        }
        SectionCard("日夜") {
            ListRow("按日出日落切日夜配色", icon = OrIcons.Schedule, subtitle = p.nightStatus ?: "按手机位置算，每分钟看一次") {
                Switch(p.night, PhoneHub::setNight)
            }
            if (p.night) p.nightNow?.let { Note(if (it) "现在是夜间，已告诉仪表" else "现在是白天，已告诉仪表") }
            Note("仪表设置里「日夜」选「跟手机」时才按这里切；选「白天」「夜间」时仪表不变")
        }
        SectionCard("底图") {
            ListRow("推底图给仪表", icon = OrIcons.Map, subtitle = "手机现画一张 1.2 km 见方的图，走出 300 米再画一张") { Switch(p.mapPush && Amap.hasKey, PhoneHub::setMapPush, enabled = Amap.hasKey) }
            if (!Amap.hasKey) Note(Amap.NEED_KEY, icon = OrIcons.Key)
        }
    }
}
