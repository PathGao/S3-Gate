package io.github.pathgao.s3gate.nav

import android.content.Context
import android.graphics.Bitmap
import android.os.SystemClock
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.async
import kotlinx.coroutines.coroutineScope
import com.amap.api.maps.model.LatLng
import io.github.pathgao.s3gate.core.gate.proto.GateIn
import io.github.pathgao.s3gate.core.geo.Gcj
import io.github.pathgao.s3gate.core.geo.PosFrame
import io.github.pathgao.s3gate.core.map.FullColor
import io.github.pathgao.s3gate.core.nav.LatLon
import kotlin.math.roundToInt

/**
 * 全彩地图帧（'M' type 5，协议 2.15）：照仪表回报的样式（G,MS）在高德虚拟屏上画一张车头朝上的图（倾斜视角、3D 楼块看表盘，
 * [FullColor.spec]），路线用 SDK 折线画（占位色）。仪表报能力位 20 时每个像素记成「两类 + 比例」、8 位下标查混色表（fmt 3，
 * 边缘保住抗锯齿）；报能力位 15 时每个像素分成语义类别、4 位（fmt 2）。这两种颜色都由表盘定；
 * 老固件换成表盘的颜色、量化成 256 色（fmt 1）。都 deflate。仪表直接贴，两帧之间自己平移旋转。
 * 虚拟屏比要的图高 2×[LOGO_CUT]，裁掉带高德标识的上下两条（同 [MapFeeder]）。
 * 要楼块的表盘（A7）开两块虚拟屏同时截：一块关建筑层、一块开，相机一样，两张的差就是楼（以前一块屏先后截两张，出一帧约 1.3 s）
 */
class FcFeeder(private val ctx: Context) {
    private var vd: VirtualDisplayAmap? = null
    /** 关建筑层的那块（只有要楼块的表盘用） */
    private var vdPlain: VirtualDisplayAmap? = null
    private var vdW = 0; private var vdH = 0
    private var shots = 0
    var lastError: String? = null; private set
    /** 上一帧各步用时（毫秒）：出图、换色（分类别）、量化 + 压缩 */
    var lastMs = Triple(0L, 0L, 0L); private set
    /** 上一帧的 zoom 和表盘屏幕最上沿正对车头离车多少米（看视野） */
    var lastView = "" ; private set
    // 分类别的缓存（源色 → 类别，和表盘无关），跨帧留着
    private val clsGround = FullColor.Classify(guessBuildings = false)
    private val clsGuess = FullColor.Classify(guessBuildings = true)
    private val mixGround = FullColor.ClassifyMix(guessBuildings = false)
    private val mixGuess = FullColor.ClassifyMix(guessBuildings = true)

    /**
     * [pos] 车（WGS-84），[bearing] 车头朝向；[route] 路线（WGS-84，没导航是 null），[passed] 路线上车走到第几段（之前的算走过的）；
     * [mix] 出 fmt 3（仪表报了能力位 20）；否则 [cls] 出 fmt 2（仪表报了能力位 15）；都不是出 fmt 1
     */
    suspend fun render(pos: LatLon, bearing: Double, frame: PosFrame, style: GateIn.MapStyle, dial: String?,
                       route: List<LatLon>?, passed: Int, cls: Boolean = false, mix: Boolean = false): ByteArray? {
        val geo = FullColor.geo(style)
        val sp = FullColor.spec(dial)
        val h = geo.h + 2 * LOGO_CUT
        if (vd == null || vdW != geo.w || vdH != h) {
            vd?.close(); vdPlain?.close(); vdPlain = null
            vd = VirtualDisplayAmap(ctx, geo.w, h); vdW = geo.w; vdH = h
        }
        val parallel = sp.buildings && PARALLEL_PLAIN
        if (parallel && vdPlain == null) vdPlain = VirtualDisplayAmap(ctx, geo.w, h)
        val (gLat, gLon) = Gcj.fromWgs(pos.lat, pos.lon)
        val lines = route?.let { lines(it, passed, pos, style) } ?: emptyList()
        val t0 = SystemClock.elapsedRealtime()
        val view = VirtualDisplayAmap.View(gLat, gLon, bearing.toFloat(), style.mPxX100 / 100.0, sp.tilt.toFloat(), sp.buildings,
            geo.au, geo.av + LOGO_CUT, lines, LOGO_CUT + geo.av - style.carY, pairPlain = !parallel)
        var plainFrame: VirtualDisplayAmap.ViewFrame? = null
        val f = if (!parallel) vd!!.renderView(view) else coroutineScope {
            // 开楼块那块量好 zoom、开始等截图时，关楼块那块拿同一个 zoom 同时去截：两张各等一次相机停稳，时间重叠
            val zoom = CompletableDeferred<Float>()
            val pj = async { vdPlain!!.renderView(view.copy(buildings = false, pairPlain = false, zoom = zoom.await())) }
            val r = vd!!.renderView(view) { zoom.complete(it) }
            if (r == null) { pj.cancel(); null } else { plainFrame = pj.await(); r }
        }
        if (f == null) { lastError = "地图出图失败或截图校验没过（${vd?.stats}）"; return null }
        val px = crop(f.bitmap, geo) ?: return null
        val plainBmp = if (parallel) plainFrame?.bitmap else f.plain
        val plain = plainBmp?.let { crop(it, geo) ?: return null }
        val t1 = SystemClock.elapsedRealtime()
        // 楼块（A7）：关、开建筑层两张图的差就是楼，地面按关楼块那张分类别（换色），楼按掩膜标；掩膜不成立时退回按颜色猜楼
        val mask = if (sp.buildings && plain != null) FullColor.Buildings.mask(plain, px, geo.w, geo.h) else null
        var out: IntArray? = null
        var classes: ByteArray? = null
        var mixes: FullColor.MixTable? = null
        var mixPx: IntArray? = null
        if (mix) {
            mixPx = if (mask != null) mixGround.apply(plain!!).also { FullColor.paintMix(it, mask, px) } else mixGuess.apply(px)
            mixes = FullColor.mixTable(mixPx)
        } else if (cls) {
            classes = if (mask != null) clsGround.apply(plain!!).also { FullColor.paintCls(it, mask, px) } else clsGuess.apply(px)
        } else {
            out = legacy(px, plain, mask, style, sp)
        }
        val t2 = SystemClock.elapsedRealtime()
        val (x, y) = frame.project(pos.lat, pos.lon)
        val meta = FullColor.Meta(style.tok, frame.id, x, y, pos.lat, pos.lon, bearing, f.mmX, f.mmY, f.zoom, f.tilt.roundToInt(), route != null, geo)
        val payload = if (mixes != null) FullColor.payload8(meta, FullColor.gtok(style), mixes)
                      else if (classes != null) FullColor.payload4(meta, FullColor.gtok(style), classes)
                      else FullColor.payload(meta, FullColor.quantize(out!!))
        lastMs = Triple(t1 - t0, t2 - t1, SystemClock.elapsedRealtime() - t2)
        lastView = "zoom %.2f 前方 %d m 截 %d 张%s%s".format(java.util.Locale.US, f.zoom, f.aheadM, f.shots + (plainFrame?.shots ?: 0),
            if (mask != null) " 楼 ${mask.count} 块" else if (sp.buildings) " 楼按颜色猜" else "", if (mixes != null) " 混色 ${mixes.table.size} 种" else if (cls) " 4 位" else "")
        lastError = null
        // debug 包留图（计时之外）：开楼块原图、关楼块原图、楼掩膜、老办法（按颜色猜楼）的结果、出图（fmt 1 的换色结果）、
        // 类别图（假色）；fmt 2 时另存同一帧的 fmt 1 载荷（fc_p1_NN.bin），电脑上对比 16 色和 256 色
        if (io.github.pathgao.s3gate.BuildConfig.DEBUG) {
            dump("fc_raw_%02d.png", px, geo)
            if (plain != null) dump("fc_plain_%02d.png", plain, geo)
            if (mask != null) {
                dump("fc_mask_%02d.png", IntArray(px.size) { i ->
                    val a = mask.alpha[i].toInt() and 0xFF; val d = mask.dark[i].toInt() and 0xFF
                    if (a == 0) 0x000000 else if (d == 0) (a shl 16) or (a shl 8) or a else ((a * (255 - d / 2) / 255) shl 16) or ((a / 3) shl 8)
                }, geo)
                dump("fc_old_%02d.png", px.copyOf().also { FullColor.Recolor(FullColor.keys(style, sp)).apply(it) }, geo)
            }
            val o = out ?: legacy(px, plain, mask, style, sp)
            dump("fc_out_%02d.png", o, geo)
            if (mixPx != null) dump("fc_cls_%02d.png", IntArray(mixPx.size) { DEBUG_CLS[FullColor.Mix.main(mixPx[it])] }, geo)
            if (classes != null) {
                dump("fc_cls_%02d.png", IntArray(classes.size) { DEBUG_CLS[classes[it].toInt() and 15] }, geo)
                runCatching {
                    java.io.File(ctx.cacheDir, "fc_p1_%02d.bin".format(shots % 16))
                        .writeBytes(FullColor.payload(meta.copy(), FullColor.quantize(o)))
                }
            }
        }
        shots++
        return payload
    }

    /** fmt 1：换成表盘的颜色（有楼块掩膜时地面按关楼块那张换、楼按掩膜上色） */
    private fun legacy(px: IntArray, plain: IntArray?, mask: FullColor.Buildings.Mask?, style: GateIn.MapStyle, sp: FullColor.Spec): IntArray =
        if (mask != null) plain!!.copyOf().also {
            FullColor.Recolor(FullColor.keys(style, sp, guessBuildings = false)).apply(it)
            FullColor.Buildings.paint(it, mask, style, sp)
        } else px.copyOf().also { FullColor.Recolor(FullColor.keys(style, sp)).apply(it) }

    /** 虚拟屏截图裁掉上下带高德标识的两条，取成 ARGB 像素 */
    private fun crop(b: Bitmap, geo: FullColor.Geo): IntArray? {
        val full = if (b.config == Bitmap.Config.ARGB_8888) b else b.copy(Bitmap.Config.ARGB_8888, false)
        if (full.width < geo.w || full.height < geo.h + LOGO_CUT) { lastError = "出图尺寸不对：${full.width}×${full.height}"; return null }
        val px = IntArray(geo.w * geo.h)
        full.getPixels(px, 0, geo.w, 0, LOGO_CUT, geo.w, geo.h)
        return px
    }

    /** 走过的（表盘要画才画）、没走的描边、没走的，三条折线，颜色用 [FullColor.Src] 的占位色，换色时换成表盘的 */
    private fun lines(route: List<LatLon>, passed: Int, pos: LatLon, s: GateIn.MapStyle): List<VirtualDisplayAmap.Line> {
        fun g(p: LatLon) = Gcj.fromWgs(p.lat, p.lon).let { LatLng(it.first, it.second) }
        val k = passed.coerceIn(0, route.size - 1)
        val car = g(pos)
        val done = route.take(k + 1).map(::g) + car
        val todo = listOf(car) + route.drop(k + 1).map(::g)
        val r = mutableListOf<VirtualDisplayAmap.Line>()
        if (s.showPassed) r += VirtualDisplayAmap.Line(done, 0xFF000000.toInt() or FullColor.Src.PASSED, s.passedW.toFloat(), 1f)
        if (s.edgeW > 0) r += VirtualDisplayAmap.Line(todo, 0xFF000000.toInt() or FullColor.Src.EDGE, (s.routeW + 2 * s.edgeW).toFloat(), 2f)
        r += VirtualDisplayAmap.Line(todo, 0xFF000000.toInt() or FullColor.Src.ROUTE, s.routeW.toFloat(), 3f)
        return r
    }

    /** debug 包留最近 16 张（adb run-as 取 cache/fc_*.png），对颜色、看楼块用 */
    private fun dump(name: String, px: IntArray, geo: FullColor.Geo) = runCatching {
        val b = Bitmap.createBitmap(IntArray(px.size) { px[it] or 0xFF000000.toInt() }, geo.w, geo.h, Bitmap.Config.ARGB_8888)
        java.io.File(ctx.cacheDir, name.format(shots % 16)).outputStream().use { b.compress(Bitmap.CompressFormat.PNG, 100, it) }
    }

    fun close() { vd?.close(); vd = null; vdPlain?.close(); vdPlain = null }

    /** 截图校验的累计（A6），看作废了多少 */
    val stats get() = vd?.stats

    companion object {
        const val LOGO_CUT = MapFeeder.LOGO_CUT
        /** 要楼块时两块虚拟屏同时截关、开楼块两张（A7 提速）。false 退回一块屏先后截两张 */
        const val PARALLEL_PLAIN = true
        /** debug 类别图的假色：地面黑、三级路由暗到亮的灰、路边、绿、蓝水、楼顶白、特殊楼粉、楼侧三层橙、楼边、路线三种 */
        private val DEBUG_CLS = intArrayOf(0x000000, 0x505050, 0x808080, 0xB0B0B0, 0x303030, 0x20A020, 0x2060E0, 0xFFFFFF,
            0xFF90C0, 0xFFC080, 0xE08030, 0x904010, 0x603018, 0xFF00FF, 0x0000FF, 0xFF0000)

        /** 从 [p] 沿 [bearing] 走 [m] 米（局部平面近似，几十米内够准）：全彩帧的锚点放到新帧到达时车的位置（A10） */
        fun ahead(p: LatLon, bearing: Double, m: Double): LatLon {
            if (m <= 0.0) return p
            val b = Math.toRadians(bearing)
            return LatLon(p.lat + m * kotlin.math.cos(b) / 111_320.0, p.lon + m * kotlin.math.sin(b) / (111_320.0 * kotlin.math.cos(Math.toRadians(p.lat))))
        }
    }
}
