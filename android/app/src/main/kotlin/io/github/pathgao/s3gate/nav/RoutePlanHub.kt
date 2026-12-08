package io.github.pathgao.s3gate.nav

import android.annotation.SuppressLint
import android.content.Context
import android.util.Log
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.geo.Gcj
import io.github.pathgao.s3gate.core.nav.LatLon
import io.github.pathgao.s3gate.core.nav.NavEvent
import io.github.pathgao.s3gate.core.route.NamedPt
import io.github.pathgao.s3gate.core.route.NoOriginalRoute
import io.github.pathgao.s3gate.core.route.OriginalRoute
import io.github.pathgao.s3gate.core.route.OriginalRouteSource
import io.github.pathgao.s3gate.core.route.Recents
import io.github.pathgao.s3gate.core.route.RoutePlan
import io.github.pathgao.s3gate.core.route.ShareFollow
import io.github.pathgao.s3gate.core.route.ShareResolver
import io.github.pathgao.s3gate.core.route.SharedTrip
import io.github.pathgao.s3gate.gate.GateHub
import io.github.pathgao.s3gate.phone.PhoneHub
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.MainScope
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** 分享导入的状态（G16） */
data class ShareUi(
    /** 「正在读取分享…」「已导入」「没读出来」 */
    val state: String,
    /** 补充说明：为什么没有原路线、为什么没坐标 */
    val note: String? = null,
    /** 拿到了原路线（能沿路挑途经点、发给仪表、算吻合度） */
    val original: Boolean = false,
    /** 每条候选和原路线的吻合度，百分比 */
    val match: Map<Int, Int> = emptyMap(),
)

/** 选路页（G7）看的 */
data class PlanUi(
    val mode: Mode = Mode.MOTO,
    val dest: NamedPt? = null,
    val destAddr: String? = null,
    /** 起点：null = 手机当前位置 */
    val from: NamedPt? = null,
    val vias: List<NamedPt> = emptyList(),
    val noHighway: Boolean = true,
    val busy: Boolean = false,
    val options: List<RoutePlan.Option> = emptyList(),
    val chosen: Int? = null,
    /** 一句提示（途经点满了、多条没算出来先给一条） */
    val error: String? = null,
    /** 算路失败（V4）：一句人话 + 一个按钮，原始错误在 detail */
    val fail: io.github.pathgao.s3gate.core.route.RouteError.Explained? = null,
    val share: ShareUi? = null,
    val recents: List<Recents.Item> = emptyList(),
    /** 分享文字里只有名字、没坐标时，填进搜索框的词 */
    val searchHint: String? = null,
)

/**
 * 选路页（G7）和高德分享导入（G16）的状态，全在主线程（高德 SDK 要求）。
 * 算路 → [RoutePlanner]；开始导航 → [PhoneHub.navigatePlanned]；导航中的分享路线跟随（偏航后只用前方途经点重算）→ [Follow]。
 */
@SuppressLint("StaticFieldLeak")  // 只存 applicationContext
object RoutePlanHub {
    private const val TAG = "S3GateRoute"
    private lateinit var ctx: Context
    private val scope: CoroutineScope = MainScope()
    private val _ui = MutableStateFlow(PlanUi())
    val ui: StateFlow<PlanUi> = _ui.asStateFlow()

    private var planner: RoutePlanner? = null
    private var paths: Map<Int, List<LatLon>> = emptyMap()
    private var trip: SharedTrip? = null
    private var original: OriginalRoute? = null
    /** 拿原路线的办法：读高德手机网页内部接口（用户 2026-12-08 批准），失败就按起终点规划。测试或要关掉时换成 [NoOriginalRoute] */
    var source: OriginalRouteSource = AmapWebRouteSource

    /** 分享短链跳转：读用户发出来的公开分享页，不调接口、不用 Key */
    var resolver = ShareResolver(HttpPage::get)

    fun init(c: Context) {
        if (::ctx.isInitialized) return
        ctx = c.applicationContext
        _ui.value = _ui.value.copy(recents = Recents.decode(prefs().getString("recents", null)))
    }

    private fun prefs() = ctx.getSharedPreferences("routes", Context.MODE_PRIVATE)
    private fun set(f: PlanUi.() -> PlanUi) { _ui.value = _ui.value.f() }

    /** 上一次算路用的输入；和现在一样就不自动重算（V7） */
    private var lastKey: RoutePlan.Key? = null
    private var autoJob: kotlinx.coroutines.Job? = null
    private fun key(u: PlanUi) = RoutePlan.Key(u.mode, u.noHighway, u.from, u.vias, u.dest)

    /**
     * 自动算路（V7）：终点、途经点、车型、高速开关、起点一变，等 300 毫秒（连着改只算最后一次）就算；输入没变不算。
     * 选路页没有「算路线」按钮了，失败时由失败提示里的按钮再算
     */
    private fun auto() {
        autoJob?.cancel()
        autoJob = scope.launch {
            kotlinx.coroutines.delay(300)
            if (RoutePlan.shouldAutoCalc(lastKey, key(_ui.value), PhoneHub.navigating)) calc()
        }
    }

    /** 进选路页：车型跟仪表，「不走高速」按车型给默认值；[dest] 给了就预填 */
    fun open(dest: Place?) {
        val mode = GateHub.current.mode ?: Mode.MOTO
        trip = null; original = null; paths = emptyMap(); lastKey = null
        _ui.value = PlanUi(mode = mode, noHighway = RoutePlan.defaultNoHighway(mode), recents = _ui.value.recents,
            dest = dest?.let { NamedPt(it.name, it.gcj.lat, it.gcj.lon) }, destAddr = dest?.address)
        auto()
    }

    private val reset: PlanUi.() -> PlanUi = { copy(options = emptyList(), chosen = null, error = null, fail = null) }
    fun setMode(m: Mode) { set { reset().copy(mode = m, noHighway = RoutePlan.defaultNoHighway(m)) }; auto() }
    fun setNoHighway(on: Boolean) { set { reset().copy(noHighway = on) }; auto() }
    fun setDest(p: Place) { set { reset().copy(dest = NamedPt(p.name, p.gcj.lat, p.gcj.lon), destAddr = p.address, searchHint = null) }; auto() }
    fun setDest(r: Recents.Item) { set { reset().copy(dest = r.pt, destAddr = r.address) }; auto() }
    fun clearFrom() { set { reset().copy(from = null) }; auto() }

    /** 失败提示里的按钮（V4）：重试同一组输入，或换成汽车 + 不走高速再算 */
    fun fix(f: io.github.pathgao.s3gate.core.route.RouteError.Fix) {
        if (f == io.github.pathgao.s3gate.core.route.RouteError.Fix.USE_CAR) { set { reset().copy(mode = Mode.CAR, noHighway = true) }; auto() }
        else { lastKey = null; calc() }
    }

    /** 加途经点：满 3 个或和已有的重复时说一句 */
    fun addVia(p: Place) {
        val v = RoutePlan.addVia(_ui.value.vias, NamedPt(p.name, p.gcj.lat, p.gcj.lon), _ui.value.dest)
        if (v == null) set { copy(error = if (vias.size >= RoutePlan.MAX_VIAS) "最多 ${RoutePlan.MAX_VIAS} 个途经点" else "这个点已经在路线里了") }
        else { set { reset().copy(vias = v) }; auto() }
    }

    fun removeVia(i: Int) { set { reset().copy(vias = vias.filterIndexed { k, _ -> k != i }) }; auto() }

    fun choose(id: Int) = set { copy(chosen = id) }

    /** 算路：有原路线时沿原路线挑途经点、只要一条；否则按选路页的终点、途经点、开关多条对比 */
    fun calc() {
        val u = _ui.value
        val dest = u.dest ?: return
        if (PhoneHub.navigating) { set { copy(error = "正在导航：先结束当前导航再选路") }; return }
        lastKey = key(u)
        val e = PhoneHub.amapEngine() ?: run { set { copy(error = if (!Amap.hasKey) Amap.NEED_KEY else PhoneHub.NEED_AGREE) }; return }
        val p = planner ?: RoutePlanner(e, ctx).also { planner = it }
        val o = original
        val from = u.from ?: here()
        val vias = if (o != null) ShareFollow.Tracker(o, from?.let { LatLon(it.lat, it.lon) }).viasFromStart().map(::along) else u.vias
        val strategy = RoutePlan.strategy(u.mode, u.noHighway, multiple = o == null)
        set { copy(busy = true, error = null, fail = null, options = emptyList(), chosen = null) }
        val req = RoutePlanner.Req(u.mode, from, dest, vias, strategy)
        fun done(r: Result<RoutePlanner.Out>, retried: Boolean) {
            r.onSuccess { out ->
                paths = out.paths
                val match = o?.let { orig -> out.options.associate { opt -> opt.id to ShareFollow.match(io.github.pathgao.s3gate.core.route.RouteLine(orig.pts), paths[opt.id].orEmpty()).percent } }.orEmpty()
                set { copy(busy = false, options = out.options, chosen = out.options.firstOrNull()?.id, share = share?.copy(match = match),
                    error = if (retried) "多条对比没算出来，先给一条" else null) }
            }.onFailure { err ->
                // 被新的一次算路取代的：不重试、不报（自动算路时连着改会出现）
                if (err.message == RoutePlanner.REPLACED) return
                // 多条失败时退一步只要一条，还失败才报错
                if (!retried && req.strategy.multiple) { p.calc(req.copy(strategy = req.strategy.copy(multiple = false))) { done(it, true) }; return }
                set { copy(busy = false, fail = io.github.pathgao.s3gate.core.route.RouteError.calc(err, u.mode)) }
            }
        }
        p.calc(req) { done(it, false) }
    }

    /** 选中的那条开始导航；记进「最近去过」；有原路线时开始跟随 */
    fun go(simulate: Boolean) {
        val u = _ui.value
        val id = u.chosen ?: return
        val dest = u.dest ?: return
        val r = Recents.push(u.recents, Recents.Item(dest.name, u.destAddr, dest.lat, dest.lon))
        prefs().edit().putString("recents", Recents.encode(r)).apply()
        set { copy(recents = r) }
        val o = original
        Follow.begin(o, u, here())
        PhoneHub.navigatePlanned(dest.name, id, simulate, o?.pts?.map { wgs(it) })
    }

    // ---------------- G16 分享导入 ----------------

    /** 收到分享文字（安卓分享到本 App）：先在本地解析，没坐标再跟短链跳转；读出起终点后预填选路页 */
    fun importShare(text: String) {
        open(null)
        set { copy(share = ShareUi("正在读取地图分享…")) }
        scope.launch {
            val r = withContext(Dispatchers.IO) { resolver.resolve(text) }
            val t = r.trip
            if (t == null) {
                Log.i(TAG, "分享没读出坐标：${r.why}")
                set { copy(share = ShareUi("没读出路线", listOfNotNull(r.why, r.names?.let { "已把「${it.second}」填进搜索框，搜到后点它设为终点" }).joinToString("；")),
                    searchHint = r.names?.second) }
                return@launch
            }
            trip = t
            val mode = t.mode ?: _ui.value.mode
            val loaded = withContext(Dispatchers.IO) { source.load(t) }
            original = loaded.getOrNull()
            val note = buildList {
                if (original == null) add(loaded.exceptionOrNull()?.message ?: NoOriginalRoute.WHY)
                if (t.elebike) add("电动车路线按自行车算")
                if (t.vias.size > RoutePlan.MAX_VIAS) add("分享里有 ${t.vias.size} 个途经点，只用前 ${RoutePlan.MAX_VIAS} 个")
            }.joinToString("；").ifEmpty { null }
            Log.i(TAG, "分享已导入：${t.from?.name ?: "当前位置"} → ${t.to.name}，${mode.label}，途经 ${t.vias.size}，原路线 ${original?.pts?.size ?: 0} 点")
            set {
                copy(mode = mode, noHighway = RoutePlan.defaultNoHighway(mode), dest = t.to, destAddr = null, from = t.from?.takeIf { far(it) },
                    vias = t.vias.take(RoutePlan.MAX_VIAS), share = ShareUi("已导入：${t.from?.name ?: "当前位置"} → ${t.to.name}", note, original != null))
            }
            auto()
        }
    }

    /** 分享的起点离手机现在的位置 1 km 以内就从当前位置出发（多数情况：在家里规划、在家里出发） */
    private fun far(p: NamedPt): Boolean {
        val h = here() ?: return true
        return !RoutePlan.near(h, p, 1_000.0)
    }

    /** 搜索结果、最近去过那一行的「离你 3.2 km」（V9、V19）；没定位时 null */
    fun away(lat: Double, lon: Double): String? = RoutePlan.awayText(here(), NamedPt("", lat, lon))

    /** 手机当前位置（GCJ-02），没有 null */
    private fun here(): NamedPt? = PhoneHub.lastFix()?.let { w -> Gcj.fromWgs(w.lat, w.lon).let { NamedPt("当前位置", it.first, it.second) } }

    private fun along(p: LatLon) = NamedPt("沿分享路线", p.lat, p.lon)

    private fun wgs(p: LatLon) = Gcj.toWgs(p.lat, p.lon).let { LatLon(it.first, it.second) }

    /**
     * 按分享原路线导航时的跟随（G16）：记录在原路线上走到哪；高德判定偏航、自己重算完后，再从当前位置按「回归点以后」的途经点算一次、
     * 换成这条继续导，不会被拽回去补走跳过的途经点。导航结束就停。
     */
    object Follow {
        private var tracker: ShareFollow.Tracker? = null
        private var mode = Mode.MOTO
        private var noHighway = true
        private var dest: NamedPt? = null
        private var yawAt = 0L
        private var ours = false
        private var lastOursAt = 0L
        private var pos: LatLon? = null

        fun begin(o: OriginalRoute?, u: PlanUi, from: NamedPt?) {
            tracker = o?.let { ShareFollow.Tracker(it, from?.let { f -> LatLon(f.lat, f.lon) }) }
            mode = u.mode; noHighway = u.noHighway; dest = u.dest
            yawAt = 0L; ours = false; lastOursAt = 0L
            PhoneHub.navListener = if (tracker == null) null else { e -> scope.launch { on(e) } }
            PhoneHub.amapEngine()?.yawHook = if (tracker == null) null else { { yawAt = GateHub.now() } }
        }

        private fun end() {
            tracker = null
            PhoneHub.navListener = null
            PhoneHub.amapEngine()?.yawHook = null
        }

        private fun on(e: NavEvent) {
            val t = tracker ?: return
            when (e) {
                is NavEvent.Loc -> { val g = Gcj.fromWgs(e.pos.lat, e.pos.lon); LatLon(g.first, g.second).let { pos = it; t.onFix(it) } }
                // 高德偏航重算好了（不是我们自己发起的）：按原路线再算一次
                is NavEvent.Route -> if (!ours && yawAt != 0L && GateHub.now() - yawAt < 30_000) { yawAt = 0L; reroute(t) }
                is NavEvent.Ended, is NavEvent.Arrived -> end()
                else -> {}
            }
        }

        private fun reroute(t: ShareFollow.Tracker) {
            val p = pos ?: return
            val d = dest ?: return
            if (GateHub.now() - lastOursAt < 8_000) return
            val e = PhoneHub.amapEngine() ?: return
            val pl = planner ?: RoutePlanner(e, ctx).also { planner = it }
            val vias = t.viasAhead(p).map(::along)
            lastOursAt = GateHub.now(); ours = true
            Log.i(TAG, "偏航：从原路线 %.1f km 处往后按 ${vias.size} 个途经点重算".format(t.rejoin(p) / 1000))
            pl.calc(RoutePlanner.Req(mode, NamedPt("当前位置", p.lat, p.lon), d, vias, RoutePlan.strategy(mode, noHighway, multiple = false))) { r ->
                ours = false
                r.onSuccess { out -> out.options.firstOrNull()?.let { e.startPlanned(it.id, false) } }
                    .onFailure { Log.i(TAG, "按原路线重算失败，沿用高德的路线：${it.message}") }
            }
        }
    }
}

/** 分享短链跳转用的网页读取：不自动跟随跳转，http 换成 https（安卓默认不许明文），10 秒连接、15 秒读超时 */
private object HttpPage {
    private const val UA = "Mozilla/5.0 (Linux; Android 14) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0 Mobile Safari/537.36"

    fun get(url: String): ShareResolver.Page {
        val u = if (url.startsWith("http://")) "https://" + url.removePrefix("http://") else url
        val host = runCatching { java.net.URI(u).host.orEmpty() }.getOrDefault("")
        // 只跟高德自己的域名，不被分享页带去别的网站
        require(host == "amap.com" || host.endsWith(".amap.com")) { "跳到了地图分享以外的网站（$host）" }
        val c = java.net.URL(u).openConnection() as java.net.HttpURLConnection
        try {
            c.instanceFollowRedirects = false
            c.connectTimeout = 10_000; c.readTimeout = 15_000
            c.setRequestProperty("User-Agent", UA)
            c.setRequestProperty("Accept-Language", "zh-CN,zh;q=0.9")
            val code = c.responseCode
            if (code in 300..399) return ShareResolver.Page(c.getHeaderField("Location"), "")
            if (code >= 400) error("网页返回 $code")
            // 分享页不大；最多读 512 KB
            val body = c.inputStream.use { s ->
                val out = java.io.ByteArrayOutputStream()
                val buf = ByteArray(8192)
                while (out.size() < 512 * 1024) { val n = s.read(buf); if (n < 0) break; out.write(buf, 0, n) }
                out.toString(Charsets.UTF_8.name())
            }
            return ShareResolver.Page(null, body)
        } finally { c.disconnect() }
    }
}
