package io.github.pathgao.s3gate.phone

import android.Manifest
import android.annotation.SuppressLint
import android.content.Context
import android.content.pm.PackageManager
import android.location.LocationManager
import android.os.Handler
import android.os.Looper
import android.util.Log
import io.github.pathgao.s3gate.core.gate.bulk.Bulk
import io.github.pathgao.s3gate.core.gate.bulk.BulkTracker
import io.github.pathgao.s3gate.core.gate.img.TextImagePackets
import io.github.pathgao.s3gate.core.gate.proto.GateIn
import io.github.pathgao.s3gate.core.gate.proto.MotoNav
import io.github.pathgao.s3gate.core.geo.Gcj
import io.github.pathgao.s3gate.core.geo.PosFrame
import io.github.pathgao.s3gate.core.gate.proto.Caps
import io.github.pathgao.s3gate.core.map.FullColor
import io.github.pathgao.s3gate.core.map.MapPush
import io.github.pathgao.s3gate.core.nav.LatLon
import io.github.pathgao.s3gate.core.nav.NavBridge
import io.github.pathgao.s3gate.core.nav.NavEvent
import io.github.pathgao.s3gate.core.nav.NavOut
import io.github.pathgao.s3gate.core.nav.NavView
import io.github.pathgao.s3gate.core.nav.SimSpeed
import io.github.pathgao.s3gate.core.route.RouteError
import io.github.pathgao.s3gate.core.phone.MusicFeed
import io.github.pathgao.s3gate.core.phone.MusicNow
import io.github.pathgao.s3gate.core.phone.NightFeed
import io.github.pathgao.s3gate.core.phone.NotifyRules
import io.github.pathgao.s3gate.core.phone.PhoneNote
import io.github.pathgao.s3gate.core.phone.SunTimes
import io.github.pathgao.s3gate.core.phone.WeatherOut
import io.github.pathgao.s3gate.gate.DialCatalog
import io.github.pathgao.s3gate.gate.GateHub
import io.github.pathgao.s3gate.nav.Amap
import io.github.pathgao.s3gate.nav.FcFeeder
import io.github.pathgao.s3gate.nav.LinkRate
import io.github.pathgao.s3gate.nav.MapFeeder
import io.github.pathgao.s3gate.nav.NavEngine
import io.github.pathgao.s3gate.nav.NavEngineAmap
import io.github.pathgao.s3gate.nav.NavEngineDemo
import io.github.pathgao.s3gate.nav.NavSink
import io.github.pathgao.s3gate.nav.Place
import io.github.pathgao.s3gate.ride.RideHub
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.time.Instant
import java.time.ZoneId
import kotlin.math.roundToInt

/** 导航页（S9）看的 */
data class NavUi(
    val view: NavView = NavView(),
    /** 正在用的引擎：「导航」「模拟导航」「演示路线」「巡航」，没在导航是 null */
    val engine: String? = null,
    val dest: String? = null,
    val status: String? = null,
    val searching: Boolean = false,
    val results: List<Place> = emptyList(),
    val searchError: String? = null,
    /** 底图推送的现状 */
    val mapStatus: String? = null,
    /** 模拟导航（高德模拟、演示路线）暂停中、车速 km/h（G12） */
    val simPaused: Boolean = false,
    val simKmh: Int = 0,
    /** 开导航时没算出路线（V5）：卡片换成失败态。导航起来了或结束了清掉 */
    val fail: io.github.pathgao.s3gate.core.route.RouteError.Explained? = null,
    /** 搜索失败给人看的（V4），原始错误在 detail */
    val searchFail: io.github.pathgao.s3gate.core.route.RouteError.Explained? = null,
    /** 刚搜的词；搜到 0 条时结果区写「没搜到」（V8），没搜过是 null */
    val searched: String? = null,
)

/** 手机服务页（S18）看的 */
data class PhoneUi(
    val weather: Boolean = true,
    val music: Boolean = true,
    val calls: Boolean = true,
    val notes: Boolean = false,
    val night: Boolean = true,
    val mapPush: Boolean = true,
    /** 仪表地图：弯道急缓上色 `#Q`、清爽模式 `#w`（G8、G14），存手机，默认都关（同仪表默认） */
    val curve: Boolean = false,
    val clean: Boolean = false,
    val weatherStatus: String? = null,
    val nightNow: Boolean? = null,
    val nightStatus: String? = null,
    val noteStatus: String? = null,
    val callStatus: String? = null,
    val musicNow: MusicNow? = null,
    val listener: Boolean = false,
    val allowed: Set<String> = emptySet(),
    /** 最近发过通知的 App（包名 → 名字），供勾选 */
    val seen: Map<String, String> = emptyMap(),
)

/**
 * 手机服务（B5）：导航、天气、来电、音乐、通知、日夜、底图。全部状态只在 [GateHub.dispatcher] 里读写，和仪表会话同一个线程；
 * 安卓回调（主线程、绑定线程）一律转进来。界面只读 [nav]、[phone]。
 *
 * 发给仪表：文字走 GateHub.feed；'B' 图片按栏编号、渲染、分片后走 GateHub.sendBinary；要排在图片后面的文字（`#SN`、天气）走
 * GateHub.sendAfterBinary。仪表重连（连上的那一刻）补发导航、日夜、音乐、天气、底图和路线。
 */
@SuppressLint("StaticFieldLeak")  // 只存 applicationContext
object PhoneHub {
    private lateinit var ctx: Context
    private val scope by lazy { CoroutineScope(SupervisorJob() + GateHub.dispatcher) }
    private val main = Handler(Looper.getMainLooper())

    private val _nav = MutableStateFlow(NavUi())
    val nav: StateFlow<NavUi> = _nav.asStateFlow()
    private val _phone = MutableStateFlow(PhoneUi())
    val phone: StateFlow<PhoneUi> = _phone.asStateFlow()

    // ---- 导航 ----
    private var navFrame: PosFrame? = null
    private val bridge = NavBridge(::hhmm) { frame() }

    /** 演示路线、高德模拟导航时位置是假的：车速、`#p` 由导航给，手机 GPS 的不发（RideHub 看这个） */
    internal val simulating get() = _nav.value.engine.let { it == ENGINE_DEMO || it == ENGINE_AMAP_SIM }

    /** 导航、底图、电子眼用的坐标系：模拟时用导航自己的，平时用手机 `#p` 的那个 */
    private fun frame(): PosFrame? = if (simulating) navFrame else RideHub.posFrame ?: navFrame
    private var amap: NavEngine? = null
    private var demo: NavEngineDemo? = null
    private var navTicker: Job? = null
    private var lastSimV = -1
    private val cruiseIdle = io.github.pathgao.s3gate.core.nav.CruiseIdle()

    // ---- 其他服务 ----
    private val night = NightFeed()
    private val musicFeed = MusicFeed()
    private val rules = NotifyRules()
    private var music: MusicBridge? = null
    private var calls: CallWatcher? = null
    private var weather: WeatherOut? = null
    private var weatherAt = 0L
    /** 最近一次查成功的时刻（兜底链判断旧数据还能不能用） */
    private var weatherOkAt = 0L
    private var weatherBusy = false
    private var lastPos: LatLon? = null
    private var lastPosAt = 0L

    // ---- 二进制 ----
    private val imgId = IntArray(16)
    private val bulk = BulkTracker()
    private var feeder: MapFeeder? = null
    /** 链路实测速度（大块数据从排队到仪表确认），底图、全彩帧的提前量都用它（A10） */
    private val link = LinkRate()
    private var mapBusy = false
    private var rasterCount = 0
    // 全彩帧（'M' 5）：仪表报了能力位 14 和地图表盘样式（G,MS）才出
    private var fcFeeder: FcFeeder? = null
    /** 最近推的那张四色底图（仪表 G,MR 要时重发，A4） */
    private var lastRaster: Pair<ByteArray, String>? = null
    private var fcBusy = false
    private val fcPlan = FullColor.Planner()
    private var fcCount = 0
    private var route: List<LatLon>? = null
    private var routeVer = 0
    private var lastLoc: NavEvent.Loc? = null
    private var wasConnected = false

    fun init(c: Context) {
        if (::ctx.isInitialized) return
        ctx = c.applicationContext
        io.github.pathgao.s3gate.CrashLog.install(ctx)
        io.github.pathgao.s3gate.nav.NavVoice.init(ctx)
        val p = prefs()
        _phone.value = PhoneUi(
            weather = p.getBoolean("weather", true), music = p.getBoolean("music", true), calls = p.getBoolean("calls", true),
            notes = p.getBoolean("notes", false), night = p.getBoolean("night", true), mapPush = p.getBoolean("map", true),
            curve = p.getBoolean("curve", false), clean = p.getBoolean("clean", false),
            allowed = p.getStringSet("allowed", null)?.toSet() ?: DEFAULT_ALLOWED,
            seen = p.getStringSet("seen", emptySet())!!.associateWith { label(it) },
        )
        main.post { music = MusicBridge(ctx) { m -> scope.launch { onMusic(m) } }; calls = CallWatcher(ctx, ::ring, ::callEnd) }
        scope.launch {
            var k = 0
            while (isActive) { second(k++); delay(1_000) }
        }
    }

    // ================= 界面调用 =================

    fun setWeather(on: Boolean) = toggle("weather", on) { copy(weather = on) }.also { if (on) scope.launch { refreshWeather(true) } }
    fun setMusic(on: Boolean) = toggle("music", on) { copy(music = on) }
    fun setCalls(on: Boolean) = toggle("calls", on) { copy(calls = on) }
    fun setNotes(on: Boolean) = toggle("notes", on) { copy(notes = on) }
    fun setNight(on: Boolean) = toggle("night", on) { copy(night = on) }
    fun setMapPush(on: Boolean) = toggle("map", on) { copy(mapPush = on) }
    fun setCurve(on: Boolean) = toggle("curve", on) { copy(curve = on) }
    fun setClean(on: Boolean) = toggle("clean", on) { copy(clean = on) }

    fun allow(pkg: String, on: Boolean) = scope.launch {
        val s = _phone.value.allowed.toMutableSet().apply { if (on) add(pkg) else remove(pkg) }
        prefs().edit().putStringSet("allowed", s).apply()
        _phone.value = _phone.value.copy(allowed = s)
    }

    /** 权限、通知使用权可能变了（界面回到前台时调） */
    fun permissionsChanged() = scope.launch { services() }
    internal fun listenerChanged() = scope.launch { services() }

    /** 立刻拉一次天气推给仪表 */
    fun weatherNow() = scope.launch { refreshWeather(true) }

    /** 演示路线（不要 Key、不要定位） */
    fun startDemo() = scope.launch {
        dropGhost()
        stopEngines()
        val d = demo ?: NavEngineDemo(sink, scope).also { demo = it }
        navFrame = null
        _nav.value = _nav.value.copy(engine = ENGINE_DEMO, dest = "庆春路（演示）", status = null, simPaused = false, simKmh = SimSpeed.START, fail = null)
        d.start(SimSpeed.START / 3.6f)
        startTicker()
    }

    fun search(keyword: String) = scope.launch {
        if (keyword.isBlank()) return@launch
        _nav.value = _nav.value.copy(searching = true, searchError = null, searchFail = null)
        val near = lastPos?.let { Gcj.fromWgs(it.lat, it.lon) }?.let { LatLon(it.first, it.second) }
        val r = withContext(Dispatchers.Main) { Amap.search(ctx, keyword, near) }
        _nav.value = _nav.value.copy(searching = false, results = r.getOrDefault(emptyList()), searchError = r.exceptionOrNull()?.message,
            searchFail = r.exceptionOrNull()?.let(RouteError::search), searched = keyword)
    }

    /**
     * 地图导航到 [p]；[simulate] 用地图 SDK 的模拟导航（从手机当前位置出发）。[mode] 不给就跟仪表车型；
     * [noHighway] 只在失败后「改用汽车、不走高速再算」时为真
     */
    fun navigate(p: Place, simulate: Boolean, mode: io.github.pathgao.s3gate.core.gate.proto.Mode? = null, noHighway: Boolean = false) = scope.launch {
        if (!Amap.ready(ctx)) { _nav.value = _nav.value.copy(status = if (!Amap.hasKey) Amap.NEED_KEY else NEED_AGREE); return@launch }
        dropGhost()
        stopEngines()
        val from = if (simulate) lastPos?.let { Gcj.fromWgs(it.lat, it.lon) }?.let { LatLon(it.first, it.second) } else null
        val m = mode ?: GateHub.current.mode ?: io.github.pathgao.s3gate.core.gate.proto.Mode.MOTO
        lastNav = LastNav(p, simulate, m)
        val err = withContext(Dispatchers.Main) {
            runCatching {
                val e = amap ?: NavEngineAmap(ctx, sink).also { amap = it }
                e.start(p, m, simulate, from, noHighway)
            }.exceptionOrNull()
        }
        navFrame = null
        _nav.value = _nav.value.copy(engine = if (simulate) ENGINE_AMAP_SIM else ENGINE_AMAP, dest = p.name, results = emptyList(),
            simPaused = false, simKmh = NavEngineAmap.EMU_KMH, fail = err?.let { RouteError.calc(it, m) })
        if (err == null) startTicker()
    }

    /** 刚同意地图隐私说明（V15）：底图那行马上改成现状，不等下一次定位 */
    fun amapAgreed() = scope.launch {
        _nav.value = _nav.value.copy(mapStatus = if (_phone.value.mapPush && !GateHub.current.connected) "底图：连上仪表后推送" else null)
    }

    /** 上一次从路线页直接发起的导航，失败卡片「重试」「改用汽车」用 */
    private data class LastNav(val p: Place, val simulate: Boolean, val mode: io.github.pathgao.s3gate.core.gate.proto.Mode)
    private var lastNav: LastNav? = null
    /** 选路页发起的导航失败时，「重试」回选路页重新算（选路页有完整的终点、途经点） */
    val canRetryHere get() = lastNav != null

    /** 失败卡片的按钮（V5）：[useCar] 为真时按汽车、不走高速再算 */
    fun retryNav(useCar: Boolean) {
        val l = lastNav ?: return
        if (useCar) navigate(l.p, l.simulate, io.github.pathgao.s3gate.core.gate.proto.Mode.CAR, noHighway = true) else navigate(l.p, l.simulate, l.mode)
    }

    fun stopNav() = scope.launch {
        if (bridge.isCruising) { endCruise(null); return@launch }
        io.github.pathgao.s3gate.nav.NavService.stop(ctx)
        ghostPlan.set(null)   // 先撤原路线，下面的 `C` 才不会触发重发；`#o` 在最后发
        stopEngines()
        onNav(NavEvent.Ended(GateHub.now()))
        _nav.value = _nav.value.copy(engine = null, dest = null, status = null, fail = null)
        pushGhost()
    }

    // ---- G6 巡航、G3 更快路线、G12 模拟暂停调速 ----

    /** 巡航（不设目的地）：高德 AimlessMode 只报电子眼、限速、安全提示；仪表收 `#z,1`。10 分钟没动自动退出 */
    fun startCruise() = scope.launch {
        if (!Amap.ready(ctx)) { _nav.value = _nav.value.copy(status = if (!Amap.hasKey) Amap.NEED_KEY else NEED_AGREE); return@launch }
        if (bridge.isCruising) return@launch
        dropGhost()
        stopEngines()
        if (bridge.isActive) onNav(NavEvent.Ended(GateHub.now()))
        val ok = withContext(Dispatchers.Main) {
            runCatching { (amap ?: NavEngineAmap(ctx, sink).also { amap = it }).startCruise() }.getOrDefault(false)
        }
        if (!ok) { _nav.value = _nav.value.copy(status = "巡航没能开始，稍后再试"); return@launch }
        navFrame = null
        val now = GateHub.now()
        cruiseIdle.start(now)
        lastPos?.let { cruiseIdle.pos(now, it) }
        onNav(NavEvent.Cruise(now, true))
        _nav.value = _nav.value.copy(engine = ENGINE_CRUISE, dest = null, results = emptyList(), status = null, fail = null)
        startTicker()
    }

    private suspend fun endCruise(why: String?) {
        cruiseIdle.stop()
        amap?.let { e -> withContext(Dispatchers.Main) { runCatching { e.stopCruise() } } }
        io.github.pathgao.s3gate.nav.NavService.stop(ctx)
        onNav(NavEvent.Cruise(GateHub.now(), false))
        _nav.value = _nav.value.copy(engine = null, dest = null, status = why)
        if (why != null) Log.i(TAG, "巡航结束：$why")
    }

    /** 导航页「换这条」：换到高德建议的更快路线 */
    fun acceptFaster() = scope.launch { amap?.let { e -> withContext(Dispatchers.Main) { e.acceptFaster() } } }

    /** 模拟导航暂停 / 继续（高德模拟、演示路线） */
    fun simPause(on: Boolean) = scope.launch {
        when (_nav.value.engine) {
            ENGINE_DEMO -> demo?.pause(on)
            ENGINE_AMAP_SIM -> amap?.let { e -> withContext(Dispatchers.Main) { e.pause(on) } }
            else -> return@launch
        }
        _nav.value = _nav.value.copy(simPaused = on)
    }

    /** 模拟导航换车速 km/h */
    fun simSpeed(kmh: Int) = scope.launch {
        when (_nav.value.engine) {
            ENGINE_DEMO -> demo?.speed(kmh)
            ENGINE_AMAP_SIM -> amap?.let { e -> withContext(Dispatchers.Main) { e.simSpeed(kmh) } }
            else -> return@launch
        }
        _nav.value = _nav.value.copy(simKmh = kmh)
    }

    // ---- 选路页（G7）、分享路线（G16）：nav/RoutePlanHub 调 ----

    /** 高德导航引擎（选路页要用同一个实例算路，结果才能直接开始导航）；没 Key、没同意时 null。主线程调 */
    internal fun amapEngine(): NavEngineAmap? =
        if (!Amap.ready(ctx)) null else (amap as? NavEngineAmap) ?: NavEngineAmap(ctx, sink).also { amap = it }

    /** 导航事件旁听（dispatcher 里调）：分享路线跟随看定位、偏航后的新路线、结束 */
    @Volatile internal var navListener: ((NavEvent) -> Unit)? = null

    /** 手机最近的定位（WGS-84），选路页的起点 */
    internal fun lastFix(): LatLon? = lastPos

    /** 是否在导航（选路页导航中不让算路：算路会换掉正在导的路线） */
    val navigating get() = _nav.value.engine != null

    /**
     * 选路页选好的那条（[routeId]，选路页刚算出来的）开始导航（G7）。[ghost] 是分享来的原路线（WGS-84），有就发 'M' type 4（仪表能力位 19）
     */
    fun navigatePlanned(dest: String, routeId: Int, simulate: Boolean, ghost: List<LatLon>?) = scope.launch {
        demo?.stop()
        lastNav = null
        // 先换成新的原路线（还不发）：起导航这一下旧导航的 `C` 随时会到，到了按新的补发，不会把旧的带回来
        ghostPlan.set(ghost)
        val err = withContext(Dispatchers.Main) {
            runCatching { (amapEngine() ?: error(if (!Amap.hasKey) Amap.NEED_KEY else NEED_AGREE)).startPlanned(routeId, simulate) }.exceptionOrNull()
        }
        if (err != null) {
            _nav.value = _nav.value.copy(engine = if (simulate) ENGINE_AMAP_SIM else ENGINE_AMAP, dest = dest, status = null,
                fail = RouteError.Explained("导航没能开始", RouteError.Fix.RETRY, err.message))
            dropGhost(); return@launch
        }
        navFrame = null
        // 模拟起步车速和地图模拟一样（V12），档位高亮跟着
        _nav.value = _nav.value.copy(engine = if (simulate) ENGINE_AMAP_SIM else ENGINE_AMAP, dest = dest, results = emptyList(),
            simPaused = false, simKmh = NavEngineAmap.EMU_KMH, fail = null)
        startTicker()
        pushGhost()
    }

    /** 原路线（G16）：现在生效的那条、仪表上那份的坐标系，和 `C` 之后的补发（core/map/GhostPlan） */
    private val ghostPlan = io.github.pathgao.s3gate.core.map.GhostPlan()

    /** 开的不是分享路线的导航（或巡航、演示）：撤掉原路线，发 `#o` */
    private fun dropGhost() { ghostPlan.set(null); pushGhost() }

    /** 原路线发给仪表：仪表报了能力位 19 才发；去掉时发 `#o`（协议 2.5、2.15） */
    private fun pushGhost() {
        val f = frame()
        when (val a = ghostPlan.next(GateHub.current.has(Caps.GHOST), f?.id)) {
            io.github.pathgao.s3gate.core.map.GhostPlan.Act.None -> {}
            io.github.pathgao.s3gate.core.map.GhostPlan.Act.Off -> { bulk.clear(Bulk.TYPE_GHOST); GateHub.feed(listOf(MotoNav.GHOST_OFF)) }
            is io.github.pathgao.s3gate.core.map.GhostPlan.Act.Send -> {
                val g = ghostPlan.pts ?: return
                MapPush.ghost(f ?: return, g)?.let { ghostPlan.sent(a.frame); sendBulk(Bulk.TYPE_GHOST, it, "原路线 ${g.size} 点") }
            }
        }
    }

    /** 弯道急缓上色、清爽模式（G8、G14）：存手机，连上、重连和改开关时发；仪表没报能力位 19 就不发（[Caps.MAP_TOGGLES]） */
    private fun mapToggles() {
        if (!GateHub.current.has(Caps.MAP_TOGGLES)) return
        val p = _phone.value
        GateHub.feed(listOf(MotoNav.curve(p.curve), MotoNav.clean(p.clean)))
    }

    // ================= 仪表、手机定位、通知（都在 dispatcher 或转进来） =================

    /** GateHub 的通知监听（dispatcher 里） */
    internal fun onGate(m: GateIn, now: Long) {
        when (m) {
            GateIn.AnswerCall -> main.post {
                val why = calls?.answer()
                if (why != null) scope.launch { _phone.value = _phone.value.copy(callStatus = "仪表请求接听：$why") }
            }
            GateIn.WeatherWanted -> refreshWeather(false)
            GateIn.MusicQuery -> if (_phone.value.music) main.post { val n = music?.now(); if (n != null) scope.launch { onMusic(n, force = true) } }
            is GateIn.MusicKey -> if (_phone.value.music) {
                GateHub.feed(listOf(MotoNav.musicAck(2)))
                val before = musicFeed.now
                main.post {
                    val have = music?.key(m.key) ?: false
                    main.postDelayed({
                        val after = music?.now()
                        scope.launch { GateHub.feed(listOf(MusicFeed.ack(have, after != null && after != before))) }
                    }, 800)
                }
            }
            is GateIn.BulkAck -> { bulk.onAck(m.type, m.id); link.ack(m.type, m.id, GateHub.now()) }
            // 仪表说一份缺哪些片（能力位 17，协议 2.15）：原来那一轮发完了才补，只补缺的；对不上的留给 8 秒整份重发
            is GateIn.BulkMissing -> if (GateHub.current.has(Caps.BULK_MISS) && !GateHub.binaryQueued("M${m.type}"))
                bulk.repair(m.type, m.id, m.parts, m.seqs, GateHub.mtu, GateHub.now())?.let { (p, c) ->
                    GateHub.sendBinary("M${p.type}", c, "[M ${p.type} ${p.id} 补 ${c.size}/${m.parts} 片]")
                }
            // 仪表的全彩帧不能用了、四色底图早放掉了（A4）：马上重发最近那张，不等下一次换图
            GateIn.MapWanted -> lastRaster?.let { (p, what) -> sendBulk(Bulk.TYPE_RASTER, p, "$what（仪表要）") }
            // 换了表盘：路名栏的画法跟表盘走（C59 大字），变了就把最近的路名按新表盘重画。
            // 导航会话、推帧都不停：换表盘只是换订阅（G,MS），手机照新样式重出全彩帧（docs/operation-logic.md「地图订阅」）
            is GateIn.DialIs, is GateIn.ModeIs -> {
                Log.i(TAG, "仪表 ${if (m is GateIn.ModeIs) "模式 ${m.mode}" else "表盘 ${(m as GateIn.DialIs).mode}/${m.index}"}，" +
                    "导航${if (bridge.isActive) "进行中" else "没在导航"}")
                roadText?.let { t -> if (TextImageRenderer.style(MotoNav.Slot.ROAD, dialCode()) != roadStyle) image(MotoNav.Slot.ROAD, t) }
            }
            is GateIn.MapStyle -> Log.i(TAG_MAP, if (m.tok == 0) "仪表地图订阅：停（不是地图表盘）" else "仪表地图订阅：样式 ${m.tok}，${m.w}×${m.h} 车 ${m.carX},${m.carY}")
            // 握手完成（READY）：马上补发完整状态，不等每秒的轮询（轮询只是兜底，LEGACY 老固件没有 G,H）
            is GateIn.Hello -> { if (!wasConnected) { wasConnected = true; resendAll("握手完成") } }
            else -> {}
        }
    }

    /** 手机 GPS 定位（WGS-84，RideHub 转来，dispatcher 里） */
    internal fun onPos(p: LatLon, now: Long) {
        lastPos = p; lastPosAt = now
        cruiseIdle.pos(now, p)
        if (!simulating) maybeRaster(p)
    }

    internal fun onNote(n: PhoneNote) = scope.launch {
        val label = label(n.pkg)
        if (n.pkg !in _phone.value.seen) {
            val seen = _phone.value.seen + (n.pkg to label)
            prefs().edit().putStringSet("seen", seen.keys).apply()
            _phone.value = _phone.value.copy(seen = seen)
        }
        if (!_phone.value.notes || !GateHub.current.connected) return@launch
        val out = rules.offer(n, _phone.value.allowed, bridge.nextTurnM())
        if (out == null) { _phone.value = _phone.value.copy(noteStatus = "没转发 $label：${rules.lastReason}"); return@launch }
        image(MotoNav.Slot.NOTE_TITLE, out.title)
        image(MotoNav.Slot.NOTE_BODY, out.body)
        GateHub.sendAfterBinary(out.msg, ext = true)
        _phone.value = _phone.value.copy(noteStatus = "已转发 $label：${out.title}")
    }

    // ================= 内部 =================

    private val sink = object : NavSink {
        override fun event(e: NavEvent) { scope.launch { onNav(e) } }
        override fun status(s: String?) { scope.launch { _nav.value = _nav.value.copy(status = s) } }
        // 开导航时算路失败（V5）：卡片换成失败态，停掉计时
        override fun failed(e: Throwable) { scope.launch {
            navTicker?.cancel()
            _nav.value = _nav.value.copy(status = null, fail = RouteError.calc(e, lastNav?.mode ?: GateHub.current.mode ?: io.github.pathgao.s3gate.core.gate.proto.Mode.MOTO))
        } }
    }

    private fun onNav(e: NavEvent) {
        if (navFrame == null) when (e) {
            is NavEvent.Route -> e.pts.firstOrNull()?.let { navFrame = PosFrame(it.lat, it.lon) }
            is NavEvent.Loc -> navFrame = PosFrame(e.pos.lat, e.pos.lon)
            else -> {}
        }
        out(bridge.on(e))
        when (e) {
            is NavEvent.Route -> {
                val f = frame()
                if (f != null) MapPush.route(f, e.pts, e.lights)?.let { sendBulk(Bulk.TYPE_ROUTE, it, "路线 ${e.pts.size} 点") }
                pushGhost()
                feeder?.invalidate()
                route = e.pts
                routeVer++
            }
            is NavEvent.Loc -> {
                // 模拟导航、演示路线，或真导航时手机 GPS 断了：车速和位置由这里发（平时 PhoneFeed 按手机 GPS 发）
                if (simulating || GateHub.now() - lastPosAt > 3_000) simPos(e)
                if (!simulating) lastPos = e.pos
                if (bridge.isCruising) cruiseIdle.pos(e.t, e.pos)
                maybeRaster(e.pos)
                lastLoc = e
                maybeFc(e)
            }
            is NavEvent.Arrived -> _nav.value = _nav.value.copy(status = "已到达")
            else -> {}
        }
        _nav.value = _nav.value.copy(view = bridge.view)
        navListener?.invoke(e)
    }

    private fun simPos(e: NavEvent.Loc) {
        val f = frame() ?: return
        val v = (e.speedMps * 3.6f).roundToInt()
        val msgs = mutableListOf<String>()
        if (v != lastSimV) { msgs += "#v,$v"; lastSimV = v }
        val (x, y) = f.project(e.pos.lat, e.pos.lon)
        msgs += "#p,${f.id},$x,$y,${e.bearing.roundToInt()},$v"
        GateHub.feed(msgs)
    }

    private fun out(o: List<NavOut>) {
        val texts = mutableListOf<String>()
        var clear = false
        for (x in o) when (x) {
            is NavOut.Text -> { texts += x.msg; if (x.msg == MotoNav.CLEAR) clear = true }
            is NavOut.Image -> { if (texts.isNotEmpty()) { GateHub.feed(texts.toList()); texts.clear() }; image(x.slot, x.text) }
        }
        if (texts.isNotEmpty()) GateHub.feed(texts)
        // `C` 会让仪表连原路线一起清掉。直接开新导航时旧导航的结束是异步报回来的，`C` 可能晚于新原路线到仪表：还有生效的原路线就重发
        if (clear && ghostPlan.cleared()) { Log.i(TAG, "发了 C，原路线重发"); pushGhost() }
    }

    private fun startTicker() {
        // G9：导航、巡航期间持唤醒锁（前台服务），结束时放
        io.github.pathgao.s3gate.nav.NavService.start(ctx)
        if (navTicker?.isActive == true) return
        navTicker = scope.launch {
            while (isActive) {
                delay(100)
                if (!bridge.isActive && !bridge.isCruising) { if (_nav.value.engine == null) break else continue }
                out(bridge.tick(GateHub.now()))
                _nav.value = _nav.value.copy(view = bridge.view)
            }
        }
    }

    private suspend fun stopEngines() {
        io.github.pathgao.s3gate.nav.NavVoice.let { v -> withContext(Dispatchers.Main) { v.stopSpeaking() } }
        if (bridge.isCruising) endCruise(null)
        demo?.stop()
        amap?.let { e -> withContext(Dispatchers.Main) { runCatching { e.stop() } } }
    }

    // 路名栏最近画的文字和画法（换表盘时看要不要重画）
    private var roadText: String? = null
    private var roadStyle: TextImageRenderer.Style? = null

    /** 仪表现在的表盘编号（如 C59），不知道是 null */
    private fun dialCode(): String? {
        val st = GateHub.current
        return st.mode?.let { m -> st.dials?.getOrNull(m.ordinal)?.let { DialCatalog.find(m, it)?.code } }
    }

    /** 'B' 栏 [slot] 画 [text]（null 清空）：编号 +1、渲染、分片。路名栏按现在的表盘选画法 */
    private fun image(slot: Int, text: String?) {
        val dial = if (slot == MotoNav.Slot.ROAD) dialCode() else null
        if (slot == MotoNav.Slot.ROAD) { roadText = text; roadStyle = TextImageRenderer.style(slot, dial) }
        if (!GateHub.current.connected) return
        val id = (imgId[slot] + 1) and 0xFF
        imgId[slot] = id
        val ext = slot >= 12
        val img = text?.let { TextImageRenderer.render(slot, it, dial) }
        if (io.github.pathgao.s3gate.BuildConfig.DEBUG && slot == MotoNav.Slot.ROAD && text != null) debugRoad(text, dial, img)
        if (img == null) {
            GateHub.sendBinary("B$slot", listOf(TextImagePackets.clear(slot, id)), TextImagePackets.summary(slot, id, null, ""), ext)
            return
        }
        val chunks = TextImagePackets.split(slot, id, img, GateHub.mtu) ?: return
        GateHub.sendBinary("B$slot", chunks, TextImagePackets.summary(slot, id, img, text), ext)
    }

    /** debug 包：路名栏这次发的图、按协议表的画法、一个长路名，存进 cache/img_road_*.bin（宽、高各 2 字节小端 + 4 位灰度），电脑上比对 */
    private fun debugRoad(text: String, dial: String?, img: io.github.pathgao.s3gate.core.gate.img.Gray4?) {
        fun save(name: String, g: io.github.pathgao.s3gate.core.gate.img.Gray4?) = runCatching {
            if (g == null) return@runCatching
            java.io.File(ctx.cacheDir, "img_road_$name.bin").writeBytes(
                byteArrayOf(g.w.toByte(), (g.w shr 8).toByte(), g.h.toByte(), 0) + g.data)
        }
        save("sent", img)
        save("std", TextImageRenderer.render(MotoNav.Slot.ROAD, text))
        save("c59", TextImageRenderer.render(MotoNav.Slot.ROAD, text, TextImageRenderer.JUNCTION))
        save("long_c59", TextImageRenderer.render(MotoNav.Slot.ROAD, "进入 北京市海淀区中关村南大街辅路", TextImageRenderer.JUNCTION))
        save("long_std", TextImageRenderer.render(MotoNav.Slot.ROAD, "进入 北京市海淀区中关村南大街辅路"))
        // C59 长路名两行：3、5、8、12 个字和带行政区的全称，改后（两行）和改前（34 号一行截断）
        val v1 = TextImageRenderer.Style(160, 34f, 34f, bold = true, stroke = 1.2f)
        listOf("解放路", "中关村大街", "京藏高速公路辅路", "首都机场第二高速公路辅路", "北京市海淀区中关村南大街辅路").forEachIndexed { i, n ->
            save("n${i}_new", TextImageRenderer.render(MotoNav.Slot.ROAD, n, TextImageRenderer.JUNCTION))
            save("n${i}_old", TextImageRenderer.render(MotoNav.Slot.ROAD, n, TextImageRenderer.JUNCTION, v1))
        }
    }

    private fun sendBulk(type: Int, payload: ByteArray, what: String) {
        val idle = GateHub.binaryIdle()
        val id = bulk.add(type, payload, GateHub.now())
        link.start(type, id, payload.size, GateHub.now(), idle && GateHub.current.connected)
        sendPending(type, id, payload, what)
    }

    private fun sendPending(type: Int, id: Int, payload: ByteArray, what: String) {
        if (!GateHub.current.connected) return
        val chunks = Bulk.split(type, id, payload, GateHub.mtu) ?: return
        // 协议日志带上整份载荷（base64），电脑上 tools/preview.sh --replay 能把底图和路线画出来（B6）
        val b64 = java.util.Base64.getEncoder().encodeToString(payload)
        GateHub.sendBinary("M$type", chunks, "[M $type $id ${payload.size} 字节 $what] b64=$b64")
    }

    private fun maybeRaster(p: LatLon) {
        if (!_phone.value.mapPush || mapBusy || !GateHub.current.connected) return
        if (!Amap.ready(ctx)) {
            _nav.value = _nav.value.copy(mapStatus = if (!Amap.hasKey) Amap.NEED_KEY else "底图：先在路线页同意地图隐私说明")
            return
        }
        val f = frame() ?: return
        val fd = feeder ?: MapFeeder(ctx, link).also { feeder = it }
        // 该换图（按提前量预测，A10）或者路线上还有没预取的图
        if (!fd.wants(p, GateHub.now(), route.takeIf { bridge.isActive })) return
        mapBusy = true
        CoroutineScope(Dispatchers.Main).launch {
            val payload = runCatching { fd.step(p, f) }.getOrNull()
            scope.launch {
                mapBusy = false
                if (payload == null) { fd.lastError?.let { _nav.value = _nav.value.copy(mapStatus = "底图：$it") }; return@launch }
                rasterCount++
                lastRaster = payload to "底图"
                sendBulk(Bulk.TYPE_RASTER, payload, "底图 ${fd.summary()}")
                _nav.value = _nav.value.copy(mapStatus = "底图：已推 $rasterCount 张（${payload.size / 1024} KB）")
            }
        }
    }

    /**
     * 全彩帧：仪表在地图表盘上（G,MS）、支持 'M' 5 时，按 [FullColor.Planner] 的触发出一帧。同一时刻只出一帧；
     * 上一份二进制还没发完时只有换样式、换路线才插队（新帧会作废队列里旧的未发片）
     */
    private fun maybeFc(e: NavEvent.Loc) {
        val st = GateHub.current
        if (!_phone.value.mapPush || fcBusy || !st.connected) return
        val style = st.mapStyle
        if (st.hello?.has(Caps.MAP_FC) != true || style == null) { fcPlan.reset(); return }
        if (!Amap.ready(ctx)) return
        val f = frame() ?: return
        val dial = st.mode?.let { m -> st.dials?.getOrNull(m.ordinal)?.let { DialCatalog.find(m, it)?.name } }
        val sp = FullColor.spec(dial)
        // 仪表认 4 位类别（能力位 15）：发 fmt 2，颜色由表盘定，换配色、换同视角的表盘不用重出；只有视角变了才算换样式。
        // 视角号里加上楼块（表盘名定的倾角、楼块不在 G,MS 里）
        // 仪表认混色（能力位 20）：发 fmt 3，和 fmt 2 一样颜色由表盘定、只比视角号
        val mix = st.hello?.has(Caps.MAP_MIX) == true
        val cls = mix || st.hello?.has(Caps.MAP_CLS) == true
        val key = if (cls) FullColor.gtok(style) * 31 + sp.hashCode() else style.tok
        val (xd, yd) = f.project(e.pos.lat, e.pos.lon)
        val x = xd / 10.0; val y = yd / 10.0
        val rt = route.takeIf { bridge.isActive }
        val rv = if (rt != null) routeVer else -1
        val now = GateHub.now()
        val why = fcPlan.due(style, sp, rv, x, y, e.bearing.toDouble(), now, e.speedMps.toDouble(), key) ?: return
        if (!GateHub.binaryIdle() && why != FullColor.Why.STYLE && why != FullColor.Why.ROUTE) return
        val fd = fcFeeder ?: FcFeeder(ctx).also { fcFeeder = it }
        val passed = rt?.let { nearestSeg(it, e.pos) } ?: 0
        // 锚点放在新帧到达仪表时车的位置（车速 × 实测提前量，A10）
        val aim = FcFeeder.ahead(e.pos, e.bearing.toDouble(), fcPlan.aheadM(e.speedMps.toDouble()))
        val (axd, ayd) = f.project(aim.lat, aim.lon)
        fcBusy = true
        CoroutineScope(Dispatchers.Main).launch {
            val t0 = GateHub.now()
            val payload = runCatching { fd.render(aim, e.bearing.toDouble(), f, style, dial, rt, passed, cls, mix) }.getOrNull()
            scope.launch {
                fcBusy = false
                if (payload == null) { _nav.value = _nav.value.copy(mapStatus = "全彩：${fd.lastError ?: "出图失败"}"); return@launch }
                // 出图这一两秒里仪表换了表盘或配色：这帧照的是旧样式，不发（L3）。fmt 2 只看视角：换配色照发
                val now2 = GateHub.current.mapStyle
                if (now2 == null || (if (cls) FullColor.gtok(now2) != FullColor.gtok(style) else now2.tok != style.tok)) return@launch
                fcPlan.sent(style, rv, axd / 10.0, ayd / 10.0, e.bearing.toDouble(), now, key)
                fcPlan.took(GateHub.now() - t0, link.ms(payload.size.toDouble()).toLong())
                fcCount++
                val (a, b, c) = fd.lastMs
                sendBulk(TYPE_FC, payload, "全彩帧 ${why.name} 出图 $a 换色 $b 压缩 $c ms 共 ${GateHub.now() - t0} ms ${fd.lastView} " +
                    "提前 ${fcPlan.lead()} ms 前移 %.0f m 链路 %.1f KB/s；${fd.stats}".format(java.util.Locale.US, fcPlan.aheadM(e.speedMps.toDouble()), link.rate / 1000))
                _nav.value = _nav.value.copy(mapStatus = "全彩：已推 $fcCount 帧（${payload.size / 1024} KB）")
            }
        }
    }

    /** 路线上离 [p] 最近的那一段的段号（局部平面近似） */
    private fun nearestSeg(r: List<LatLon>, p: LatLon): Int {
        val k = kotlin.math.cos(p.lat * kotlin.math.PI / 180)
        var best = 0; var bd = Double.MAX_VALUE
        for (i in 0 until r.size - 1) {
            val ax = (r[i].lon - p.lon) * k; val ay = r[i].lat - p.lat
            val bx = (r[i + 1].lon - p.lon) * k; val by = r[i + 1].lat - p.lat
            val dx = bx - ax; val dy = by - ay; val l2 = dx * dx + dy * dy
            val t = if (l2 == 0.0) 0.0 else (-(ax * dx + ay * dy) / l2).coerceIn(0.0, 1.0)
            val ex = ax + dx * t; val ey = ay + dy * t
            val d = ex * ex + ey * ey
            if (d < bd) { bd = d; best = i }
        }
        return best
    }

    private fun second(k: Int) {
        val c = GateHub.current.connected
        lastLoc?.let { maybeFc(it) }   // 定时触发：车停着也每 15 秒续一帧（仪表 30 秒没新帧回退四色）
        if (c && !wasConnected) resendAll("连上")
        wasConnected = c
        if (k % 60 == 0) nightTick()
        if (bridge.isCruising && cruiseIdle.shouldStop(GateHub.now())) scope.launch { endCruise("连续 10 分钟没动，已自动退出巡航") }
        if (k % 5 == 0) services()
        if (c && _phone.value.weather && weatherAt != 0L && GateHub.now() - weatherAt > WEATHER_EVERY_MS) refreshWeather(true)
        if (c && GateHub.binaryIdle()) bulk.due(GateHub.now()).forEach { sendPending(it.type, it.id, it.payload, "重发") }
    }

    /**
     * 仪表刚连上（握手完成）：补发一份完整快照，不靠增量（仪表断开时清了导航）：导航（方向距离、行程、车道、路况、电子眼、提示条、
     * 两张路名图）、日夜、音乐、天气、最近的四色底图和路线；全彩帧等握手后的 G,MS 照新样式重出。
     * 导航快照只在导航进行中才有（[NavBridge.resend] 看 isActive）：没在导航时仪表那边本来就是空的
     */
    private fun resendAll(why: String) {
        val now = GateHub.now()
        val nav = bridge.resend()
        Log.i(TAG, "补发完整状态（$why）：导航${if (bridge.isActive) " ${nav.size} 条" else "没在导航"}，" +
            "大块数据 ${bulk.all(now).count { it.type != TYPE_FC }} 份")
        out(nav)
        night.resend()?.let { GateHub.feed(listOf(it)) } ?: nightTick()
        if (_phone.value.music) main.post { music?.now()?.let { m -> scope.launch { onMusic(m, force = true) } } }
        weather?.let { pushWeather(it) }
        bulk.all(now).filter { it.type != TYPE_FC }.forEach { sendPending(it.type, it.id, it.payload, "重连补发") }
        bulk.clear(TYPE_FC)   // 旧的全彩帧照的可能是旧样式，等握手后的 G,MS 重出
        pushGhost()   // 原路线：握手后才知道有没有能力位 19；发过的已在上面随大块数据补发（坐标系没变就不再发）
        mapToggles()  // 弯急上色、清爽模式：仪表断开后的值不一定还在，按手机存的补发
        feeder?.invalidate()
        fcPlan.reset()
    }

    /** 开关和权限 → 起停各个监听 */
    private fun services() {
        val ui = _phone.value
        val c = GateHub.current.connected
        val listener = NoteListener.granted(ctx)
        main.post {
            if (c && ui.music && listener) music?.start() else music?.stop()
            if (c && ui.calls) calls?.start() else calls?.stop()
        }
        val callStatus = when {
            !has(Manifest.permission.READ_PHONE_STATE) -> "没给「电话」权限，收不到来电"
            !has(Manifest.permission.READ_CALL_LOG) -> "没给「通话记录」权限，仪表只显示「来电」不显示号码"
            !has(Manifest.permission.ANSWER_PHONE_CALLS) -> "没给接听权限，仪表上按住接听不起作用"
            else -> _phone.value.callStatus?.takeIf { it.startsWith("仪表请求接听") }
        }
        _phone.value = _phone.value.copy(listener = listener, callStatus = callStatus)
    }

    private fun ring(number: String?, name: String?) = scope.launch {
        if (!_phone.value.calls || !GateHub.current.connected) return@launch
        image(MotoNav.Slot.CALLER, name ?: number ?: "来电")
        GateHub.sendAfterBinary(MotoNav.callStart(number))
        _phone.value = _phone.value.copy(callStatus = "来电：${name ?: number ?: "未知号码"}")
    }

    private fun callEnd() = scope.launch { GateHub.feed(listOf(MotoNav.CALL_END)) }

    private fun onMusic(m: MusicNow, force: Boolean = false) {
        _phone.value = _phone.value.copy(musicNow = m)
        if (!_phone.value.music || !GateHub.current.connected) return
        val (msg, imgs) = musicFeed.update(m, force)
        imgs.forEach { (slot, t) -> image(slot, t) }
        msg?.let { GateHub.sendAfterBinary(it) }
    }

    private fun nightTick() {
        if (!_phone.value.night) return
        val p = position()
        if (p == null) { _phone.value = _phone.value.copy(nightStatus = "等一次定位才能算日出日落"); return }
        val t = System.currentTimeMillis()
        val isNight = SunTimes.isNight(t, p.lat, p.lon)
        val s = SunTimes.of(t, p.lat, p.lon)
        _phone.value = _phone.value.copy(nightNow = isNight, nightStatus = "日出 ${fmt(s.riseUtcMs)}，日落 ${fmt(s.setUtcMs)}")
        night.update(isNight)?.let { if (GateHub.current.connected) GateHub.feed(listOf(it)) }
    }

    private fun fmt(utcMs: Long?) = utcMs?.let { Instant.ofEpochMilli(it).atZone(ZoneId.systemDefault()).toLocalTime().withSecond(0).withNano(0).toString() } ?: "--"

    private fun refreshWeather(force: Boolean) {
        if (!_phone.value.weather) return
        val cached = weather
        if (!force && cached != null && GateHub.now() - weatherAt < WEATHER_FRESH_MS) { pushWeather(cached); return }
        // 没和风 Key 也查：兜底链（G10）先和风、再 Open-Meteo、再 3 小时内的旧数据
        val p = position() ?: run { _phone.value = _phone.value.copy(weatherStatus = "等一次定位才能查天气"); return }
        if (weatherBusy) return
        weatherBusy = true
        _phone.value = _phone.value.copy(weatherStatus = "查天气中…")
        scope.launch {
            val r = WeatherFeed.fetchAny(p, weather, if (weatherOkAt == 0L) -1 else GateHub.now() - weatherOkAt)
            weatherBusy = false
            weatherAt = GateHub.now()
            val w = r.out ?: run { _phone.value = _phone.value.copy(weatherStatus = r.note); return@launch }
            if (r.source != io.github.pathgao.s3gate.core.phone.WeatherSource.CACHE) { weather = w; weatherOkAt = weatherAt }
            pushWeather(w)
            _phone.value = _phone.value.copy(weatherStatus = "已更新（${r.note}）")
        }
    }

    private fun pushWeather(w: WeatherOut) {
        if (!GateHub.current.connected) return
        GateHub.feed(listOf(MotoNav.WEATHER_RESET))
        w.images.forEach { (slot, t) -> image(slot, t) }
        GateHub.sendAfterBinary(w.extra)
        GateHub.sendAfterBinary(w.main)
    }

    /** 手机位置（WGS-84）：最近的 GPS 定位，没有就系统缓存的最后位置 */
    @SuppressLint("MissingPermission")
    private fun position(): LatLon? {
        lastPos?.let { return it }
        if (!has(Manifest.permission.ACCESS_COARSE_LOCATION) && !has(Manifest.permission.ACCESS_FINE_LOCATION)) return null
        val lm = ctx.getSystemService(LocationManager::class.java)
        val l = runCatching { lm.getProviders(true).mapNotNull { lm.getLastKnownLocation(it) }.maxByOrNull { it.time } }.getOrNull() ?: return null
        return LatLon(l.latitude, l.longitude)
    }

    private fun hhmm(t: Long): Int {
        val wall = System.currentTimeMillis() + (t - GateHub.now())
        val lt = Instant.ofEpochMilli(wall).atZone(ZoneId.systemDefault()).toLocalTime()
        return lt.hour * 100 + lt.minute
    }

    private fun toggle(key: String, on: Boolean, f: PhoneUi.() -> PhoneUi) = scope.launch {
        prefs().edit().putBoolean(key, on).apply()
        _phone.value = _phone.value.f()
        services()
        if (key == "night" && on) nightTick()
        if (key == "curve" || key == "clean") mapToggles()
    }

    /** App 名字：查得到用系统里的（安卓 11 起只看得到发过通知的 App），查不到时常见的几个用中文名 */
    fun label(pkg: String): String = runCatching {
        val pm = ctx.packageManager
        pm.getApplicationLabel(pm.getApplicationInfo(pkg, 0)).toString()
    }.getOrElse { NotifyRules.appOf(pkg).takeIf { it != MotoNav.NoteApp.OTHER }?.label ?: pkg }

    private fun has(p: String) = ctx.checkSelfPermission(p) == PackageManager.PERMISSION_GRANTED
    private fun prefs() = ctx.getSharedPreferences("phone", Context.MODE_PRIVATE)

    /** 默认勾选：微信、QQ、常见短信、钉钉 */
    private val DEFAULT_ALLOWED = setOf("com.tencent.mm", "com.tencent.mobileqq", "com.android.mms", "com.google.android.apps.messaging", "com.alibaba.android.rimet")
    /** 'M' type 5 全彩帧（协议 2.15） */
    private const val TYPE_FC = 5
    private const val TAG = "S3Gate"
    private const val TAG_MAP = "S3GateMap"
    private const val ENGINE_DEMO = "演示路线"
    const val ENGINE_AMAP = "导航"
    const val ENGINE_AMAP_SIM = "模拟导航"
    /** 没同意地图隐私说明时的提示 */
    const val NEED_AGREE = "先在路线页同意地图隐私说明"
    /** 模拟导航的两种（地图模拟、演示路线）：有暂停和车速档 */
    fun simEngine(engine: String?) = engine == ENGINE_AMAP_SIM || engine == ENGINE_DEMO
    const val ENGINE_CRUISE = "巡航"

    /** 图形导航页能不能开：高德导航、高德模拟、巡航（都由 AMapNavi 单例驱动）。演示路线不走高德，没有地图页 */
    fun mapEngine(engine: String?) = engine == ENGINE_AMAP || engine == ENGINE_AMAP_SIM || engine == ENGINE_CRUISE
    private const val WEATHER_FRESH_MS = 10 * 60_000L
    private const val WEATHER_EVERY_MS = 30 * 60_000L
}
