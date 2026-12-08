// 改自 OpenRide（https://github.com/PathGao/openride，commit 2812376，软件部分 Apache-2.0）的
// android/app/src/full/kotlin/io/github/pathgao/openride/map/VirtualDisplayAmap.kt。
// 改动：出图同时给每像素米数（AMap.getScalePerPixel）；静态图按缩放级算每像素米数；去掉 DeviceHello 尺寸计算，尺寸由 MapFeeder 定；
// 虚拟屏密度由 MapFeeder 给（2 倍密度出高清图）；静态图要 2 倍高清图。
package io.github.pathgao.s3gate.nav

import android.app.Presentation
import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.PixelFormat
import android.hardware.display.DisplayManager
import android.hardware.display.VirtualDisplay
import android.media.ImageReader
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import android.view.WindowManager
import com.amap.api.maps.AMap
import com.amap.api.maps.CameraUpdateFactory
import com.amap.api.maps.TextureMapView
import com.amap.api.maps.model.CameraPosition
import com.amap.api.maps.model.CustomMapStyleOptions
import com.amap.api.maps.model.LatLng
import com.amap.api.maps.model.Polyline
import com.amap.api.maps.model.PolylineOptions
import io.github.pathgao.s3gate.BuildConfig
import io.github.pathgao.s3gate.core.map.FullColor
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.suspendCancellableCoroutine
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull
import java.net.HttpURLConnection
import java.net.URL
import java.util.Locale
import kotlin.coroutines.resume
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.ln
import kotlin.math.pow
import kotlin.math.roundToInt
import kotlin.math.sin

/**
 * 私有 VirtualDisplay（不需要录屏授权）上放一个高德地图，截图当仪表底图。熄屏也能出图（OpenRide 模拟器 119/119）。
 * 坐标一律 GCJ-02。所有 AMap 调用在主线程
 */
class VirtualDisplayAmap(private val ctx: Context, private val width: Int, private val height: Int) {
    /** 一张图：[mPerPx] 每像素米数；[stable] 为真表示过了截图校验（[capture]），静态图退路没有校验 */
    class Frame(val bitmap: Bitmap, val mPerPx: Double, val stable: Boolean)

    /** 截图校验的累计次数（A6）：截了几张、作废几张（按原因）、几帧到时限放弃 */
    class Stats {
        var shots = 0; var gaveUp = 0
        val rejects = LinkedHashMap<String, Int>()
        val rejected get() = rejects.values.sum()
        override fun toString() = "截 $shots 张 作废 $rejected 张${if (rejects.isEmpty()) "" else rejects.entries.joinToString("，", "（", "）") { "${it.key} ${it.value}" }} 放弃 $gaveUp 帧"
    }
    val stats = Stats()

    private val main = Handler(Looper.getMainLooper())
    private val reader = ImageReader.newInstance(width, height, PixelFormat.RGBA_8888, 2).apply {
        setOnImageAvailableListener({ it.acquireLatestImage()?.close() }, main)
    }
    private var vd: VirtualDisplay? = null
    private var presentation: Presentation? = null
    private var mapView: TextureMapView? = null
    private var map: AMap? = null

    private fun ensureMap(): AMap? {
        map?.let { return it }
        return runCatching {
            val d = ctx.getSystemService(DisplayManager::class.java).createVirtualDisplay("s3gate-map", width, height, DENSITY_DPI,
                reader.surface, DisplayManager.VIRTUAL_DISPLAY_FLAG_OWN_CONTENT_ONLY, null, main)
            vd = d
            val p = Presentation(ctx, d.display)
            p.window?.setFlags(WindowManager.LayoutParams.FLAG_HARDWARE_ACCELERATED, WindowManager.LayoutParams.FLAG_HARDWARE_ACCELERATED)
            val mv = TextureMapView(p.context).also { it.onCreate(null) }
            p.setContentView(mv); p.show(); mv.onResume()
            presentation = p; mapView = mv
            mv.map.uiSettings.apply {
                isZoomControlsEnabled = false; isScaleControlsEnabled = false; isCompassEnabled = false; isMyLocationButtonEnabled = false
            }
            // 3D 楼块不要。showMapText(false) 之后截图一直是空（B6 模拟器实测），字和图标改用控制台自定义样式关掉（applyStyle），
            // MapPush.dropLabels 出图后再抹一遍作兜底。高德标识在虚拟屏左下角，MapFeeder 把虚拟屏做得比要的图高，裁掉上下两条
            mv.map.showBuildings(false)
            mv.map.mapType = MAP_TYPE
            applyStyle(mv.map)
            mv.map.also { map = it }
        }.onFailure { Log.w("S3GateMap", "SDK 地图建不起来", it) }.getOrNull()
    }

    /**
     * 用户在高德控制台（GeoHUB）做的自定义样式「我的地图样式_1」：关掉了所有标注、行政区名和边界、POI 色块、铁路地铁线、路名。
     * 离线样式文件在 assets/amap_style/<STYLE_DIR>/。读不到或 SDK 不认时照常出默认样式，字由 MapPush.dropLabels 抹（兜底）
     */
    private fun applyStyle(m: AMap) {
        runCatching {
            val am = ctx.assets
            val data = am.open("amap_style/$STYLE_DIR/style.data").use { it.readBytes() }
            val extra = am.open("amap_style/$STYLE_DIR/style_extra.data").use { it.readBytes() }
            m.setCustomMapStyle(CustomMapStyleOptions().setEnable(true).setStyleData(data).setStyleExtraData(extra))
        }.onFailure { Log.w("S3GateMap", "自定义地图样式没接上，用默认样式", it) }
    }

    /**
     * 正北朝上（仪表按 `#p` 的朝向自己转）。[wantMpp] 给了就按它调 zoom：每像素米数用投影量（东西各 300 m 的点在屏上隔多远），
     * 不用 AMap.getScalePerPixel——它按手机屏幕的密度算，和虚拟屏（[DENSITY_DPI]）对不上（模拟器 420 dpi 上大了 31%，
     * A6 四角校验量出来的，红线实测同一结论）
     */
    suspend fun renderSdk(latGcj: Double, lonGcj: Double, zoom: Float, wantMpp: Double? = null): Frame? = withContext(Dispatchers.Main) {
        val m = ensureMap() ?: return@withContext null
        val target = LatLng(latGcj, lonGcj)
        var z = (zoom + sdkZoomAdj).coerceIn(3f, 20f)
        var mpp = 0.0
        for (k in 0 until 4) {
            move(m, CameraPosition(target, z, 0f, 0f))
            val pw = m.projection.toScreenLocation(offset(latGcj, lonGcj, 270.0, 300.0))
            val pe = m.projection.toScreenLocation(offset(latGcj, lonGcj, 90.0, 300.0))
            mpp = 600.0 / hypot((pe.x - pw.x).toDouble(), (pe.y - pw.y).toDouble()).coerceAtLeast(1.0)
            if (wantMpp == null || abs(mpp / wantMpp - 1) < 0.005) break
            val d = (ln(mpp / wantMpp) / ln(2.0)).toFloat()
            z = (z + d).coerceIn(3f, 20f); sdkZoomAdj += d
        }
        // 四角校验：俯视、正北朝上，屏幕中心是目标点，四角离中心的米数按每像素米数算得出来
        val want = Want(target, width / 2, height / 2, 0f, 0f,
            ShotCheck.flatCorners(width, height, width / 2, height / 2, mpp, 0.0), ShotCheck.TOL_PX * mpp)
        val b = capture(m, want) ?: run { Log.w("S3GateMap", "SDK 截图校验没过：$stats"); return@withContext null }
        if (!online() && b.dominantColorShare() >= SINGLE_COLOR_SHARE) return@withContext null
        Frame(b, mpp, true)
    }

    /** [renderSdk] 要定每像素米数时 zoom 的修正（量出来的，后面的图一次到位） */
    private var sdkZoomAdj = 0f

    /** 一条折线：GCJ-02 点、颜色 ARGB、线宽（虚拟屏像素）、叠放次序 */
    class Line(val pts: List<LatLng>, val color: Int, val width: Float, val z: Float)

    /**
     * 全彩帧（'M' 5）的一个视角：[latGcj]/[lonGcj] 车的位置，画在虚拟屏的 ([ax], [ay])（setPointToCenter），
     * 车头朝上（[bearing]，正北 0 顺时针），锚点处地面每像素约 [mPerPx] 米，镜头倾 [tilt] 度，[buildings] 开 3D 楼块，[lines] 路线
     */
    class View(val latGcj: Double, val lonGcj: Double, val bearing: Float, val mPerPx: Double, val tilt: Float, val buildings: Boolean,
               val ax: Int, val ay: Int, val lines: List<Line>, val topY: Int = 0,
               /** 开楼块时先关着建筑层截一张同相机的（A7）。另一块虚拟屏同时截关楼块那张时传 false，这里只截开楼块的 */
               val pairPlain: Boolean = true,
               /** 用这个 zoom，不再量比例改 zoom（另一块虚拟屏已经量好了，两张图的相机要一模一样） */
               val zoom: Float? = null) {
        fun copy(buildings: Boolean = this.buildings, pairPlain: Boolean = this.pairPlain, zoom: Float? = this.zoom) =
            View(latGcj, lonGcj, bearing, mPerPx, tilt, buildings, ax, ay, lines, topY, pairPlain, zoom)
    }

    /**
     * [mmX]、[mmY]：在出好的图上量的锚点处横向、纵向每像素毫米（倾斜时纵向大）；[zoom] 实际用的缩放级；
     * [aheadM]：虚拟屏第 [View.topY] 行（表盘屏幕最上沿）正对车头的地面离车多少米，量视野用；
     * [plain]：开楼块的视角同一相机位置关掉建筑层的那张（A7 楼块差分用），不要楼块时 null；[shots] 这一帧截了几张（含作废的）
     */
    class ViewFrame(val bitmap: Bitmap, val zoom: Float, val mmX: Int, val mmY: Int, val stable: Boolean, val aheadM: Int = 0,
                    val plain: Bitmap? = null, val shots: Int = 1,
                    /** 相机实际的倾角（真机高德会按缩放级别限倾角，可能比要的小） */
                    val tilt: Float = 0f)

    private var lines = emptyList<Polyline>()
    /** 每像素米数 = k·cos(纬度)/2^zoom 里的 k（第一次出图时量） */
    private var scaleK = 0.0
    /** 高德相机 bearing 的正方向（OpenRide ANDROID.md A9：文档自相矛盾），第一次出图时用投影量：1 顺时针，-1 逆时针 */
    private var bearingSign = 0
    /** 每个倾角的 zoom 修正（见 [renderView]） */
    private val zoomAdj = HashMap<Float, Float>()

    /** [onZoom]：相机定好（zoom 量好）、开始等着截图时回调一次，另一块虚拟屏拿这个 zoom 同时去截（[View.zoom]） */
    suspend fun renderView(v: View, onZoom: ((Float) -> Unit)? = null): ViewFrame? = withContext(Dispatchers.Main) {
        val m = ensureMap() ?: return@withContext null
        val shots0 = stats.shots
        // 要楼块的先关着建筑层截一张，再开着截一张（A7）。同一相机位置（车停着）关楼块那张用上一帧的。
        // pairPlain = false：关楼块那张由另一块虚拟屏同时截，这里直接开着楼块截
        val pair = v.buildings && v.pairPlain
        val key = "%.6f,%.6f,%.1f,%.3f,%.0f,%d,%d,%d".format(Locale.US, v.latGcj, v.lonGcj, v.bearing, v.mPerPx, v.tilt, v.ax, v.ay, v.lines.map { it.pts.hashCode() * 31 + it.color }.hashCode())
        val reusePlain = pair && key == plainKey && plainShot != null
        m.showBuildings(v.buildings && (reusePlain || !v.pairPlain))
        m.setPointToCenter(v.ax, v.ay)
        lines.forEach { it.remove() }
        lines = v.lines.filter { it.pts.size >= 2 }.map { l ->
            m.addPolyline(PolylineOptions().addAll(l.pts).color(l.color).width(l.width).zIndex(l.z))
        }
        val cosLat = cos(v.latGcj * PI / 180)
        if (scaleK == 0.0) {
            move(m, CameraPosition(LatLng(v.latGcj, v.lonGcj), 16f, 0f, 0f))
            scaleK = m.scalePerPixel * 2.0.pow(16) / cosLat
        }
        var zoom = v.zoom ?: ((ln(scaleK * cosLat / v.mPerPx) / ln(2.0)).toFloat() + (zoomAdj[v.tilt] ?: 0f))
        if (bearingSign == 0) bearingSign = probeBearing(m, v, zoom.coerceIn(3f, 20f))
        // 倾斜时锚点处的横向比例和 scalePerPixel 算的不一样（模拟器实测 tilt 45 差 24%）：量出来不对就按差值改 zoom 重来，
        // 改量记在 zoomAdj 里，后面的帧一次到位
        var mmX = 0; var mmY = 0; var used = zoom
        var p0 = android.graphics.Point(); var pf = p0
        for (k in 0 until 4) {
            zoom = zoom.coerceIn(3f, 20f); used = zoom
            move(m, CameraPosition(LatLng(v.latGcj, v.lonGcj), zoom, v.tilt, (v.bearing * bearingSign + 360) % 360))
            // 量锚点处的比例：车左右各 100 m、前后各 30 m 的点在屏上相隔多远（屏幕坐标是整数，距离取长一点才准）
            p0 = m.projection.toScreenLocation(LatLng(v.latGcj, v.lonGcj))
            val pr = m.projection.toScreenLocation(offset(v.latGcj, v.lonGcj, v.bearing + 90.0, 100.0))
            val pl = m.projection.toScreenLocation(offset(v.latGcj, v.lonGcj, v.bearing - 90.0, 100.0))
            pf = m.projection.toScreenLocation(offset(v.latGcj, v.lonGcj, v.bearing.toDouble(), 30.0))
            val pb = m.projection.toScreenLocation(offset(v.latGcj, v.lonGcj, v.bearing + 180.0, 30.0))
            mmX = (200_000 / hypot((pr.x - pl.x).toDouble(), (pr.y - pl.y).toDouble()).coerceAtLeast(1.0)).roundToInt()
            mmY = (60_000 / hypot((pf.x - pb.x).toDouble(), (pf.y - pb.y).toDouble()).coerceAtLeast(1.0)).roundToInt()
            val err = mmX / (v.mPerPx * 1000)
            if (v.zoom != null || abs(err - 1) < 0.005) break
            val d = (ln(err) / ln(2.0)).toFloat()
            zoom += d
            zoomAdj[v.tilt] = (zoomAdj[v.tilt] ?: 0f) + d
        }
        val top = m.projection.fromScreenLocation(android.graphics.Point(v.ax, v.topY))
        val aheadM = hypot((top.latitude - v.latGcj) * 111320.0, (top.longitude - v.lonGcj) * 111320.0 * cosLat).roundToInt()
        if (abs(pf.x - p0.x) > 2 || pf.y >= p0.y) Log.w("S3GateMap", "前方的点不在车正上方：车 $p0 前方 $pf")
        val target = LatLng(v.latGcj, v.lonGcj)
        val camBrg = (v.bearing * bearingSign + 360) % 360
        // 四角校验：俯视的按锚点、朝向、每像素米数算四角该在哪；倾斜的没法简单算，记下相机停稳时四角的地理位置，截图时再量一次比
        val want = if (v.tilt == 0f) Want(target, v.ax, v.ay, 0f, camBrg,
            ShotCheck.flatCorners(width, height, v.ax, v.ay, mmX / 1000.0, v.bearing.toDouble()), ShotCheck.TOL_PX * mmX / 1000.0)
        else {
            // 真机高德会按缩放级别和屏幕大小限制最大倾角，相机停下的倾角可能比要的小：按停下的值校验，不然每张都判「倾角不对」
            val camTilt = m.cameraPosition?.tilt ?: v.tilt
            if (abs(camTilt - v.tilt) > 0.5f) Log.i("S3GateMap", "相机倾角被限到 %.1f（要 %.0f）".format(Locale.US, camTilt, v.tilt))
            Want(target, v.ax, v.ay, camTilt, camBrg, corners(m, target), ShotCheck.TOL_PX * mmY / 1000.0)
        }
        onZoom?.invoke(used)
        var plain: Bitmap? = null
        if (pair && !reusePlain) {
            plain = capture(m, want) ?: return@withContext null
            m.showBuildings(true)
        } else if (reusePlain) plain = plainShot
        // 只切了建筑层、相机没动：等得短一点（没画完的由 status 和像素校验挡住、退避重截）
        val b = capture(m, want, if (pair) TOGGLE_SHOT_MS else SETTLE_SHOT_MS) ?: return@withContext null
        if (!online() && b.dominantColorShare() >= SINGLE_COLOR_SHARE) return@withContext null
        if (pair) { plainKey = key; plainShot = plain } else { plainKey = null; plainShot = null }
        ViewFrame(b, used, mmX, mmY, true, aheadM, plain, stats.shots - shots0, m.cameraPosition?.tilt ?: v.tilt)
    }

    /** 关楼块那张的缓存（车停着时相机位置不变，不用每帧都重截） */
    private var plainKey: String? = null
    private var plainShot: Bitmap? = null

    /** 截图该对上的东西：[target] 该在屏上 ([ax], [ay])，相机倾角、朝向，四角的地理位置（离 [target] 的东、北米数）和容差（米） */
    private class Want(val target: LatLng, val ax: Int, val ay: Int, val tilt: Float, val bearing: Float,
                       val corners: List<Pair<Double, Double>>, val tolM: Double)

    /** 虚拟屏四个角（左上、右上、左下、右下）离 [target] 的东、北米数 */
    private fun corners(m: AMap, target: LatLng): List<Pair<Double, Double>> {
        val (kLat, kLon) = ShotCheck.mPerDeg(target.latitude)
        return listOf(0 to 0, width - 1 to 0, 0 to height - 1, width - 1 to height - 1).map { (x, y) ->
            val g = m.projection.fromScreenLocation(android.graphics.Point(x, y))
            (g.longitude - target.longitude) * kLon to (g.latitude - target.latitude) * kLat
        }
    }

    /** 截图时的相机、投影和要的对不对，不对返回原因 */
    private fun geoCheck(m: AMap, w: Want): String? {
        val c = m.cameraPosition ?: return "没有相机"
        if (abs(c.tilt - w.tilt) > 0.5f) return "倾角不对"
        if (ShotCheck.angleDiff(c.bearing.toDouble(), w.bearing.toDouble()) > 0.5) return "朝向不对"
        val p = m.projection.toScreenLocation(w.target)
        if (abs(p.x - w.ax) > 2 || abs(p.y - w.ay) > 2) return "锚点偏了"
        val err = ShotCheck.cornerErrM(w.corners, corners(m, w.target))
        if (err > w.tolM) { Log.i("S3GateMap", "四角偏 %.1f m（容差 %.1f）".format(Locale.US, err, w.tolM)); return "四角偏了" }
        return null
    }

    /**
     * 截一张能用的图（A6）：相机停稳后等 [SETTLE_SHOT_MS] 再截；只收 SDK 报渲染完成（status 1）的；相机、锚点、四角对得上；
     * 没有透明像素、没有整片没加载的瓦片（[ShotCheck.pixels]）。不过就按 [RETRY_MS] 起翻倍退避重截，总共超过 [CAPTURE_BUDGET_MS] 放弃这一帧
     */
    private suspend fun capture(m: AMap, w: Want, settle: Long = SETTLE_SHOT_MS): Bitmap? {
        delay(settle)
        val t0 = SystemClock.elapsedRealtime()
        var wait = RETRY_MS
        while (true) {
            val (b, status) = shot(m)
            stats.shots++
            val why = when {
                b == null -> "空图"
                status != 1 -> "没画完"
                else -> geoCheck(m, w) ?: run {
                    val px = IntArray(b.width * b.height)
                    b.getPixels(px, 0, b.width, 0, 0, b.width, b.height)
                    ShotCheck.pixels(px, b.width, b.height)
                }
            }
            if (why == null) return b
            if (why == "瓦片没加载") Log.i("S3GateMap", "没加载的格子颜色 ${Integer.toHexString(ShotCheck.lastBlank)}")
            stats.rejects.merge(why, 1, Int::plus)
            if (SystemClock.elapsedRealtime() - t0 + wait > CAPTURE_BUDGET_MS) {
                stats.gaveUp++
                Log.w("S3GateMap", "截图 ${CAPTURE_BUDGET_MS} ms 内没拿到能用的（最后一张：$why），放弃这一帧")
                return null
            }
            delay(wait)
            wait = (wait * 2).coerceAtMost(MAX_RETRY_MS)
        }
    }

    /** 车头朝东（bearing 90）时正东 20 m 的点该在车的正上方；在下方说明 SDK 的 bearing 是逆时针 */
    private suspend fun probeBearing(m: AMap, v: View, zoom: Float): Int {
        move(m, CameraPosition(LatLng(v.latGcj, v.lonGcj), zoom, 0f, 90f))
        val p0 = m.projection.toScreenLocation(LatLng(v.latGcj, v.lonGcj))
        val pe = m.projection.toScreenLocation(offset(v.latGcj, v.lonGcj, 90.0, 20.0))
        val sign = if (pe.y < p0.y) 1 else -1
        Log.i("S3GateMap", "高德 bearing 方向：${if (sign > 0) "顺时针" else "逆时针"}（车 $p0，正东 $pe）")
        return sign
    }

    private suspend fun move(m: AMap, target: CameraPosition) {
        withTimeoutOrNull(SETTLE_MS) {
            suspendCancellableCoroutine { c ->
                m.setOnCameraChangeListener(object : AMap.OnCameraChangeListener {
                    override fun onCameraChange(p: CameraPosition?) {}
                    override fun onCameraChangeFinish(p: CameraPosition?) { if (c.isActive) c.resume(Unit) }
                })
                m.moveCamera(CameraUpdateFactory.newCameraPosition(target))
            }
        }
    }

    private fun offset(lat: Double, lon: Double, brgDeg: Double, d: Double): LatLng {
        val b = brgDeg * PI / 180
        return LatLng(lat + d * cos(b) / 111320.0, lon + d * sin(b) / (111320.0 * cos(lat * PI / 180)))
    }

    /** 截一张：图和 SDK 报的渲染状态（1 画完了，0 没画完）。回调一直不来算空图 */
    private suspend fun shot(m: AMap): Pair<Bitmap?, Int> = withTimeoutOrNull(SHOT_TIMEOUT_MS) {
        suspendCancellableCoroutine { c ->
            m.getMapScreenShot(object : AMap.OnMapScreenShotListener {
                override fun onMapScreenShot(b: Bitmap?) {}
                override fun onMapScreenShot(b: Bitmap?, status: Int) { if (c.isActive) c.resume(b to status) }
            })
        }
    } ?: (null to 0)

    /**
     * 高德 Web 服务静态图（要 amap.webKey）：正北朝上，[zoom] 1–17。SDK 出图失败时的退路。
     * 要高清图（scale=2：返回的图边长是 size 的 2 倍，范围不变）；每像素米数按实际返回的宽算。静态图是网页标准样式，不是导航样式，四类阈值没专门对过
     */
    suspend fun fetchStatic(latGcj: Double, lonGcj: Double, zoom: Int): Frame? = withContext(Dispatchers.IO) {
        val key = BuildConfig.AMAP_WEB_KEY
        if (key.isEmpty()) return@withContext null
        val z = zoom.coerceIn(1, 17)
        val sw = (width / 2).coerceAtMost(1024); val sh = (height / 2).coerceAtMost(1024)
        // URL 含 Key，不写日志
        val loc = String.format(Locale.US, "%.6f,%.6f", lonGcj, latGcj)
        runCatching {
            val c = URL("https://restapi.amap.com/v3/staticmap?location=$loc&zoom=$z&size=${sw}*${sh}&scale=2&key=$key").openConnection() as HttpURLConnection
            c.connectTimeout = 5_000; c.readTimeout = 5_000
            try {
                if (c.responseCode != 200 || c.contentType?.startsWith("image/") != true) null
                else c.inputStream.use { BitmapFactory.decodeStream(it) }?.let {
                    Frame(it, 156543.03392 * cos(latGcj * PI / 180) / 2.0.pow(z) * sw / it.width, true)
                }
            } finally { c.disconnect() }
        }.getOrNull()
    }

    fun close() {
        main.post {
            mapView?.onDestroy(); presentation?.dismiss(); vd?.release(); reader.close()
            map = null; mapView = null; presentation = null; vd = null
        }
    }

    private fun online(): Boolean {
        val cm = ctx.getSystemService(ConnectivityManager::class.java)
        return cm.getNetworkCapabilities(cm.activeNetwork)?.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED) == true
    }

    private fun Bitmap.dominantColorShare(): Double {
        val counts = HashMap<Int, Int>()
        var n = 0
        for (y in 0 until height step 4) for (x in 0 until width step 4) { counts.merge(getPixel(x, y), 1, Int::plus); n++ }
        return (counts.values.maxOrNull() ?: 0).toDouble() / n
    }

    companion object {
        const val DENSITY_DPI = 160
        /** 普通地图配控制台「11.3.100 及以后版本」那份样式文件 */
        const val MAP_TYPE = AMap.MAP_TYPE_NORMAL
        const val STYLE_DIR = "map"
        const val SETTLE_MS = 3_000L
        /** 相机停稳后再等这么久才截（MotoNav 用 700 ms） */
        const val SETTLE_SHOT_MS = 700L
        /** 开建筑层以后等多久再截开楼块那张 */
        const val TOGGLE_SHOT_MS = 300L
        /** 截图作废后第一次重截前等多久，之后翻倍，最多 [MAX_RETRY_MS] */
        const val RETRY_MS = 250L
        const val MAX_RETRY_MS = 1_600L
        /** 一张图从第一次截到放弃最多多久（不卡住后面的帧） */
        const val CAPTURE_BUDGET_MS = 5_000L
        const val SHOT_TIMEOUT_MS = 2_000L
        const val SINGLE_COLOR_SHARE = 0.95
    }
}

/**
 * 截图校验的纯函数部分（A6，可在 JVM 上测）：四角投影误差、透明像素、整片没加载的瓦片
 */
object ShotCheck {
    /** 四角允许偏几个像素（换成米：× 每像素米数） */
    const val TOL_PX = 3.0
    /**
     * 透明：alpha 低于这个。没画到的地方 alpha 是 0；倾斜视角远处有雾、路线和水面有混合，GL 截图里 alpha 在 96–255 之间
     * （模拟器 M04 实测：96–127 有 90 个像素，128 以上占 99.98%），所以不能用 250
     */
    const val OPAQUE = 64
    /** 查没加载的瓦片用的格子边长（像素）和容许的比例：一格里全是同一种颜色、又不是地图样式里的颜色，算没加载 */
    const val CELL = 32
    const val BLANK_SHARE = 0.03

    /** 纬度 [lat] 处每度纬度、每度经度多少米（WGS-84 椭球的级数近似） */
    fun mPerDeg(lat: Double): Pair<Double, Double> {
        val p = lat * PI / 180
        return (111132.954 - 559.822 * cos(2 * p) + 1.175 * cos(4 * p)) to (111412.84 * cos(p) - 93.5 * cos(3 * p))
    }

    fun angleDiff(a: Double, b: Double) = abs(((a - b) % 360 + 540) % 360 - 180)

    /**
     * 俯视（不倾斜）的截图：屏上 ([ax], [ay]) 是目标点，车头朝 [bearing]（正北 0 顺时针）朝上，每像素 [mPerPx] 米，
     * 宽 [w] 高 [h] 的图四个角（左上、右上、左下、右下）离目标点的东、北米数
     */
    fun flatCorners(w: Int, h: Int, ax: Int, ay: Int, mPerPx: Double, bearing: Double): List<Pair<Double, Double>> {
        val b = bearing * PI / 180
        return listOf(0 to 0, w - 1 to 0, 0 to h - 1, w - 1 to h - 1).map { (x, y) ->
            val r = (x - ax) * mPerPx; val u = (ay - y) * mPerPx
            // 屏幕「上」= 车头方向 (sin b, cos b)，屏幕「右」= (cos b, -sin b)
            (u * sin(b) + r * cos(b)) to (u * cos(b) - r * sin(b))
        }
    }

    /** 四角两两最大偏差（米） */
    fun cornerErrM(want: List<Pair<Double, Double>>, got: List<Pair<Double, Double>>): Double {
        require(want.size == got.size)
        return want.indices.maxOf { hypot(want[it].first - got[it].first, want[it].second - got[it].second) }
    }

    /** 地图样式里会大片出现的颜色（街区、道路、绿地、水面、楼块，路线占位色） */
    val STYLE: IntArray = (listOf(FullColor.Src.BLOCK, FullColor.Src.GREEN, FullColor.Src.WATER, FullColor.Src.ROUTE, FullColor.Src.EDGE,
        FullColor.Src.PASSED) + FullColor.Src.ROADS.toList() + FullColor.Src.BLD_TOP.toList() + FullColor.Src.BLD_SIDE.map { it.first }).toIntArray()

    /**
     * 像素校验：有透明像素（SDK 还没画到的地方是透明的）整张作废；按 [CELL] 分格，一格全是同一种不带色相的灰、又不是 [style] 里的
     * （没加载的瓦片是一片灰底；大片水面、绿地是正常的，16 级以下水面是 #80DFFF，不在样式表里也不能算），这种格子超过 [BLANK_SHARE] 也作废。通过返回 null，否则返回原因
     */
    fun pixels(px: IntArray, w: Int, h: Int, style: IntArray = STYLE): String? {
        require(px.size == w * h)
        if (px.any { (it ushr 24) < OPAQUE }) return "透明像素"
        var cells = 0; var blank = 0
        for (cy in 0 until h / CELL) for (cx in 0 until w / CELL) {
            cells++
            val c0 = px[cy * CELL * w + cx * CELL]
            var same = true
            loop@ for (y in cy * CELL until (cy + 1) * CELL step 2) for (x in cx * CELL until (cx + 1) * CELL step 2) {
                if (px[y * w + x] != c0) { same = false; break@loop }
            }
            if (same && grey(c0) && style.none { near(it, c0) }) { blank++; lastBlank = c0 }
        }
        return if (cells > 0 && blank > cells * BLANK_SHARE) "瓦片没加载" else null
    }

    /** 不带色相的灰（三个通道差不超过 8）：高德没加载的瓦片是一片灰底；样式里的街区、道路、水、绿地都带点颜色 */
    private fun grey(c: Int): Boolean {
        val r = c shr 16 and 0xFF; val g = c shr 8 and 0xFF; val b = c and 0xFF
        return maxOf(r, g, b) - minOf(r, g, b) <= 8
    }

    /** 上一次判成没加载的格子的颜色（日志用） */
    @Volatile var lastBlank = 0

    private fun near(a: Int, b: Int): Boolean =
        abs((a shr 16 and 0xFF) - (b shr 16 and 0xFF)) <= 3 && abs((a shr 8 and 0xFF) - (b shr 8 and 0xFF)) <= 3 && abs((a and 0xFF) - (b and 0xFF)) <= 3
}
