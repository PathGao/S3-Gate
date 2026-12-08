package io.github.pathgao.s3gate.core.map

import io.github.pathgao.s3gate.core.gate.proto.GateIn
import java.io.ByteArrayOutputStream
import java.util.zip.Deflater
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.cos
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlin.math.sqrt

/**
 * 全彩地图帧（'M' type 5，协议 2.15）的纯函数部分：照仪表回报的样式（G,MS）定图片尺寸和锚点；两种格式：
 * - fmt 2（仪表报能力位 15 时）：高德截图的每个像素分成一个语义类别（[Cls]：地面、道路、楼顶、楼侧……），每像素 4 位，
 *   按 16×16 分块的顺序排（[pack4]），压成 raw deflate（[payload4]）。颜色由表盘自己的 16 色调色板定，一帧所有配色通用
 * - fmt 3（仪表报能力位 20 时）：每个像素是「两类 + 比例」（[ClassifyMix]），边上的过渡像素保住高德的抗锯齿；一帧用到的
 *   组合列成最多 256 条的混色表（[MixTable]），像素存 8 位下标（[pack8]、[payload8]）。颜色仍由表盘的 16 色定
 * - fmt 1（老固件）：把截图换成表盘的颜色，量化成 8 位调色板，压成 raw deflate（[payload]）
 * 什么时候重出一帧（[Planner]）。出图（高德虚拟屏）在 App 的 FcFeeder。
 *
 * 为什么不是 JPEG：仪表 PSRAM 剩得不多（docs/map-road-test.md「全彩帧的内存」）。JPEG 要解成 RGB565（每像素 2 字节），
 * tjpgd 解一张约 100–200 ms，只能双缓冲（两张约 1.1 MB）；调色板每像素 1 字节、inflate 快，单缓冲原地解（约 0.28 MB）。
 * 地图颜色少，256 色量化看不出损失，色块边缘也没有 JPEG 的振铃。
 */
object FullColor {
    const val HDR = 44
    const val FMT_IDX8_DEFLATE = 1
    const val FMT_CLS4_DEFLATE = 2
    const val FMT_MIX8_DEFLATE = 3
    /** 仪表上限（main/mapfc.h） */
    const val MAX_SIDE = 640
    const val MAX_PX = 640 * 512
    /** 图片在地图区外面每边多出的像素：车往前走、转弯时两帧之间平移、旋转用 */
    const val MARGIN = 32

    // ---- 每个表盘的立体参数（3D 倾斜视角带楼块的那几个）。颜色都照 G,MS 的四色，这里只有倾角和楼块的明暗 ----

    /**
     * [tilt] 镜头倾角（度，0 俯视）；[top] 楼顶从街区色往 [topTo] 混多少、[side] 背光楼侧往黑混多少（0–1），向光的侧面混一半。
     * 屏幕是 RGB565，绿色多一位，灰色容易偏绿：[topTo] 给偏蓝的颜色把色相拉回来
     */
    data class Spec(val tilt: Int, val buildings: Boolean, val top: Float = 0f, val side: Float = 0f, val topTo: Int = 0xFFFFFF)

    /** 按表盘名（固件 registry 的 name）。没列出的俯视、不要楼块 */
    fun spec(dial: String?): Spec = when (dial) {
        // 楼块要高德 zoom 约 16.5 以上才画，这两个表盘的比例尺是 0.42 m/px（dial.c，约 zoom 17）。目标颜色：
        // 暗色地面 #26313E、楼顶 #323E4E、侧面更暗；浅色楼顶近白、侧面 #A8A3A0–#C4C3C1
        "darkmap" -> Spec(45, true, top = 0.18f, side = 0.40f, topTo = 0x7A90B0)   // 暗色 3D：深蓝灰楼块，楼顶 #384656，侧面更暗
        "lightmap", "ringmap" -> Spec(45, true, top = 1f, side = 0.24f, topTo = 0xF0F0F0)   // 浅色 3D：白灰楼块，楼顶 #F0F0F0，侧面浅灰
        "junction" -> Spec(35, false)                              // 2.5D 路口：斜看、没楼块
        else -> Spec(0, false)
    }

    // ---- 图片尺寸和锚点 ----

    data class Geo(val w: Int, val h: Int, val au: Int, val av: Int)

    /**
     * 地图区（和 466 圆屏取交）的外接矩形每边加 [MARGIN]，车在图里的位置 = 车在屏上的位置 + 偏移。仪表一比一贴，
     * 锚点对准自己的车标（mapfc_xform）。超过仪表上限时等比缩小边距
     */
    fun geo(s: GateIn.MapStyle): Geo {
        val x0 = maxOf(s.x, 0); val y0 = maxOf(s.y, 0)
        val x1 = minOf(s.x + s.w, 466); val y1 = minOf(s.y + s.h, 466)
        var m = MARGIN
        while (m > 0 && (x1 - x0 + 2 * m) * (y1 - y0 + 2 * m) > MAX_PX) m--
        val w = (x1 - x0 + 2 * m).coerceIn(1, MAX_SIDE); val h = (y1 - y0 + 2 * m).coerceIn(1, MAX_SIDE)
        return Geo(w, h, (s.carX - x0 + m).coerceIn(0, w - 1), (s.carY - y0 + m).coerceIn(0, h - 1))
    }

    // ---- 颜色 ----

    /**
     * 高德出图的颜色（App 用控制台自定义样式「我的地图样式_1」，模拟器取样）和 SDK 折线的占位色。[FcFeeder] 用占位色画路线，
     * 这里再换成表盘的路线色，路线边上的过渡色跟着换（[Recolor]）
     */
    object Src {
        const val BLOCK = 0xEBF3FA
        val ROADS = intArrayOf(0xC4D2DC, 0xD0DFE8, 0xC2D0D9)   // 第三个是倾斜视角下的主路
        const val GREEN = 0xAAED95
        const val WATER = 0x82DCFA
        /** 3D 楼块的楼顶（普通、粉色的特殊楼）（2026-12-07 模拟器 zoom 16.5–17.5 取样，fc_raw_NN.png） */
        val BLD_TOP = intArrayOf(0xDAE5EE, 0xEEDEE5)
        /** 楼侧面和它的明暗：向光面（朝南）混 [Spec.side] 的一半，背光面（朝东西）混满 */
        val BLD_SIDE = listOf(0xCCD6DE to 0.5f, 0xBAC3CA to 1f, 0xDECFD6 to 0.5f)
        const val ROUTE = 0xFF00FF
        const val EDGE = 0x0000FF
        const val PASSED = 0xFF0000
    }

    private fun mix(a: Int, b: Int, t: Float): Int {
        fun ch(s: Int) = (((a shr s) and 0xFF) + (((b shr s) and 0xFF) - ((a shr s) and 0xFF)) * t).roundToInt().coerceIn(0, 255)
        return (ch(16) shl 16) or (ch(8) shl 8) or ch(0)
    }

    /**
     * 源色 → 表盘色的对照：街区、道路、绿地、水面照 G,MS；路线三种占位色换成 G,MS 的路线色。
     * [guessBuildings]：楼块按取样的楼顶、楼侧源色从街区色混（没有楼块掩膜时的老办法）；有掩膜（[Buildings]）时传 false，楼由掩膜上色
     */
    fun keys(s: GateIn.MapStyle, sp: Spec, guessBuildings: Boolean = true): List<Pair<Int, Int>> {
        val k = mutableListOf(Src.BLOCK to s.cols[0], Src.GREEN to s.cols[2], Src.WATER to s.cols[3])
        Src.ROADS.forEach { k += it to s.cols[1] }
        if (sp.buildings && guessBuildings) {
            Src.BLD_TOP.forEach { k += it to mix(s.cols[0], sp.topTo, sp.top) }
            Src.BLD_SIDE.forEach { (c, f) -> k += c to mix(s.cols[0], 0x000000, sp.side * f) }
        }
        k += Src.ROUTE to s.route
        k += Src.EDGE to s.edge
        k += Src.PASSED to s.passed
        return k
    }

    /**
     * 换色，保留抗锯齿：每个像素找离它最近的源色线段 a–b，按投影位置 t 在两种表盘色之间插值
     * （路边、楼边、路线边上的过渡像素就是两种颜色的混合）。离所有线段都远的（漏网的字、图标）当成最近那类
     */
    class Recolor(private val keys: List<Pair<Int, Int>>) {
        private val cache = HashMap<Int, Int>()

        fun map(rgb: Int): Int = cache.getOrPut(rgb and 0xFFFFFF) { compute(rgb and 0xFFFFFF) }

        fun apply(argb: IntArray) { for (i in argb.indices) argb[i] = map(argb[i]) }

        private fun compute(p: Int): Int {
            val pr = (p shr 16 and 0xFF).toFloat(); val pg = (p shr 8 and 0xFF).toFloat(); val pb = (p and 0xFF).toFloat()
            var a = 0; var ad = Float.MAX_VALUE
            for (i in keys.indices) {
                val d = d2(keys[i].first, pr, pg, pb)
                if (d < ad) { ad = d; a = i }
            }
            if (ad <= 3f * 4 * 4) return keys[a].second
            // 所有两两组合里离这个颜色最近的线段（源色都是浅色，最近的单个源色不一定是混出它的那两种之一）
            var bi = -1; var bj = -1; var bd = Float.MAX_VALUE; var bt = 0f
            for (i in keys.indices) for (j in i + 1 until keys.size) {
                val (ar, ag, ab) = rgb(keys[i].first)
                val (br, bg, bb) = rgb(keys[j].first)
                val vx = br - ar; val vy = bg - ag; val vz = bb - ab
                val l2 = vx * vx + vy * vy + vz * vz
                if (l2 == 0f) continue
                val t = (((pr - ar) * vx + (pg - ag) * vy + (pb - ab) * vz) / l2).coerceIn(0f, 1f)
                val ex = ar + vx * t - pr; val ey = ag + vy * t - pg; val ez = ab + vz * t - pb
                val d = ex * ex + ey * ey + ez * ez
                if (d < bd) { bd = d; bi = i; bj = j; bt = t }
            }
            return if (bi >= 0 && bd <= 20f * 20f) mix(keys[bi].second, keys[bj].second, bt) else keys[a].second
        }

        private fun rgb(c: Int) = Triple((c shr 16 and 0xFF).toFloat(), (c shr 8 and 0xFF).toFloat(), (c and 0xFF).toFloat())
        private fun d2(c: Int, r: Float, g: Float, b: Float): Float {
            val dr = (c shr 16 and 0xFF) - r; val dg = (c shr 8 and 0xFF) - g; val db = (c and 0xFF) - b
            return dr * dr + dg * dg + db * db
        }
    }

    // ---- 楼块掩膜（A7）----

    /**
     * 同一相机位置关、开高德建筑层各截一次，逐像素比：变了的就是楼。不再按颜色猜楼（楼顶、楼侧的源色是取样猜的，
     * 换个城市、换个样式就对不上）。连通块太小、太细的当噪声扔掉；块里最亮的那层是楼顶，比它暗的是楼侧，暗多少决定侧面混多黑。
     */
    object Buildings {
        /** 三个通道里差得最多的那个 ≥ 这个值算楼（楼顶 #DAE5EE 落在街区 #EBF3FA 上只差 17） */
        const val HARD = 6
        /** 楼边上的过渡像素：差值在 [SOFT, HARD) 之间、挨着楼的，按差值半透明混 */
        const val SOFT = 2
        /** 一个楼块至少多少像素、外接框至少几乘几、像素占外接框至少几分之一（排掉细线） */
        const val MIN_PX = 12
        const val MIN_SIDE = 3
        const val MIN_FILL = 6
        /** 比楼顶暗不到这么多（亮度比）算楼顶；暗到 [SIDE_FULL] 算背光侧面（混满 [Spec.side]） */
        const val ROOF_TOL = 0.04f
        const val SIDE_FULL = 0.15f
        /** 变了的像素超过这么多：两张图根本不是同一个画面（相机动了、瓦片换了），不用掩膜 */
        const val MAX_SHARE = 0.6f

        /**
         * [alpha] 每像素楼的覆盖（0–255，0 不是楼）；[dark] 侧面暗度（0 楼顶，255 背光侧面）；[count] 楼块数；[pixels] 楼像素数
         */
        class Mask(val w: Int, val h: Int, val alpha: ByteArray, val dark: ByteArray, val count: Int, val pixels: Int)

        private fun lum(c: Int) = (c shr 16 and 0xFF) * 299 + (c shr 8 and 0xFF) * 587 + (c and 0xFF) * 114

        private fun diff(a: Int, b: Int): Int {
            val dr = abs((a shr 16 and 0xFF) - (b shr 16 and 0xFF))
            val dg = abs((a shr 8 and 0xFF) - (b shr 8 and 0xFF))
            val db = abs((a and 0xFF) - (b and 0xFF))
            return maxOf(dr, dg, db)
        }

        /** [plain] 关楼块的图，[with] 开楼块的图（同尺寸、同相机）。两张差太多返回 null（调用方退回按颜色猜） */
        fun mask(plain: IntArray, with: IntArray, w: Int, h: Int): Mask? {
            require(plain.size == w * h && with.size == w * h)
            val n = w * h
            val d = IntArray(n) { diff(plain[it], with[it]) }
            val hard = BooleanArray(n) { d[it] >= HARD }
            if (hard.count { it } > n * MAX_SHARE) return null
            val alpha = ByteArray(n); val dark = ByteArray(n)
            val seen = BooleanArray(n)
            val q = IntArray(n)
            var count = 0; var pixels = 0
            for (s in 0 until n) {
                if (!hard[s] || seen[s]) continue
                // 4 邻接连通块
                var head = 0; var tail = 0
                q[tail++] = s; seen[s] = true
                var x0 = s % w; var x1 = x0; var y0 = s / w; var y1 = y0
                while (head < tail) {
                    val p = q[head++]; val x = p % w; val y = p / w
                    if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y
                    if (x > 0 && hard[p - 1] && !seen[p - 1]) { seen[p - 1] = true; q[tail++] = p - 1 }
                    if (x + 1 < w && hard[p + 1] && !seen[p + 1]) { seen[p + 1] = true; q[tail++] = p + 1 }
                    if (y > 0 && hard[p - w] && !seen[p - w]) { seen[p - w] = true; q[tail++] = p - w }
                    if (y + 1 < h && hard[p + w] && !seen[p + w]) { seen[p + w] = true; q[tail++] = p + w }
                }
                val bw = x1 - x0 + 1; val bh = y1 - y0 + 1
                if (tail < MIN_PX || bw < MIN_SIDE || bh < MIN_SIDE || tail * MIN_FILL < bw * bh) continue
                // 楼顶亮度：块里第 90 百分位（最亮的几个是抗锯齿边上混进来的地面色，不用最大值）
                val ls = IntArray(tail) { lum(with[q[it]]) }
                ls.sort()
                val roof = ls[(tail * 9 / 10).coerceAtMost(tail - 1)].coerceAtLeast(1)
                for (k in 0 until tail) {
                    val p = q[k]
                    val r = 1f - lum(with[p]).toFloat() / roof
                    alpha[p] = 255.toByte()
                    dark[p] = if (r < ROOF_TOL) 0 else ((r / SIDE_FULL).coerceIn(0.35f, 1f) * 255).roundToInt().toByte()
                }
                count++; pixels += tail
            }
            // 楼边：差一点点、挨着楼的像素按差值半透明，暗度跟旁边的楼像素
            for (y in 0 until h) for (x in 0 until w) {
                val p = y * w + x
                if (alpha[p] != 0.toByte() || d[p] < SOFT) continue
                var nb = -1
                for (dy in -1..1) for (dx in -1..1) {
                    val xx = x + dx; val yy = y + dy
                    if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue
                    val o = yy * w + xx
                    if (alpha[o] == 255.toByte()) nb = o
                }
                if (nb < 0) continue
                alpha[p] = (d[p] * 255 / (2 * HARD)).coerceIn(1, 254).toByte()
                dark[p] = dark[nb]
            }
            return Mask(w, h, alpha, dark, count, pixels)
        }

        /** 把楼画到换好色的 [out] 上：楼顶 = 街区色往 [Spec.topTo] 混 [Spec.top]，侧面 = 街区色往黑混 [Spec.side] × 暗度 */
        fun paint(out: IntArray, m: Mask, s: GateIn.MapStyle, sp: Spec) {
            require(out.size == m.alpha.size)
            val roof = mix(s.cols[0], sp.topTo, sp.top)
            val sides = IntArray(256) { mix(s.cols[0], 0x000000, sp.side * it / 255f) }
            for (i in out.indices) {
                val a = m.alpha[i].toInt() and 0xFF
                if (a == 0) continue
                val dk = m.dark[i].toInt() and 0xFF
                val c = if (dk == 0) roof else sides[dk]
                out[i] = if (a == 255) c else mix(out[i] and 0xFFFFFF, c, a / 255f)
            }
        }
    }

    // ---- 语义类别（fmt 2，A1 + A2）----

    /**
     * 每个像素的类别（协议 2.15「全彩帧的类别」，同固件 main/mapfc.h MAPFC_C_*）。颜色由仪表表盘自己的调色板定
     * （固件 mapfc_cls_pal：街区、道路、绿地、水面、路线三种照 G,MS，楼顶、楼侧照表盘的楼块色）
     */
    object Cls {
        const val GROUND = 0; const val ROAD_MINOR = 1; const val ROAD = 2; const val ROAD_MAIN = 3; const val ROAD_EDGE = 4
        const val GREEN = 5; const val WATER = 6; const val ROOF = 7; const val ROOF_SP = 8
        const val SIDE_LIT = 9; const val SIDE_MID = 10; const val SIDE_DARK = 11; const val BLD_EDGE = 12
        const val ROUTE = 13; const val ROUTE_EDGE = 14; const val PASSED = 15
        const val N = 16
        val ROADS = intArrayOf(ROAD, ROAD_MINOR, ROAD_MAIN)
        fun isRoad(c: Int) = c == ROAD || c == ROAD_MINOR || c == ROAD_MAIN
        fun isBuilding(c: Int) = c in ROOF..SIDE_DARK
    }

    /** 源色 → 类别（同 [keys] 的源色，不看表盘）：哪个源色是哪一类 */
    val CLS_KEYS: List<Pair<Int, Int>> = buildList {
        add(Src.BLOCK to Cls.GROUND); add(Src.GREEN to Cls.GREEN); add(Src.WATER to Cls.WATER)
        Src.ROADS.forEachIndexed { i, c -> add(c to Cls.ROADS[i]) }
        add(Src.BLD_TOP[0] to Cls.ROOF); add(Src.BLD_TOP[1] to Cls.ROOF_SP)
        Src.BLD_SIDE.forEach { (c, f) -> add(c to if (f >= 1f) Cls.SIDE_DARK else Cls.SIDE_LIT) }
        add(Src.ROUTE to Cls.ROUTE); add(Src.EDGE to Cls.ROUTE_EDGE); add(Src.PASSED to Cls.PASSED)
    }

    /**
     * 截图分类别（[Recolor] 的类别版）：离哪个源色近就是哪一类；两种源色的中间色（抗锯齿边）按离哪头近归类，
     * 地面和道路、地面和楼之间正当中那一段归过渡类（[Cls.ROAD_EDGE]、[Cls.BLD_EDGE]），仪表上画成两色各半，路边、楼边不起台阶。
     * [guessBuildings]：有楼块掩膜（[Buildings]）时传 false，不分出楼的类别（楼由掩膜标，分类用的是关楼块那张）
     */
    class Classify(private val guessBuildings: Boolean = true) {
        private val keys = CLS_KEYS.filter { guessBuildings || !Cls.isBuilding(it.second) }
        private val cache = HashMap<Int, Int>()

        fun map(rgb: Int): Int = cache.getOrPut(rgb and 0xFFFFFF) { compute(rgb and 0xFFFFFF) }

        fun apply(argb: IntArray): ByteArray = ByteArray(argb.size) { map(argb[it]).toByte() }

        private fun compute(p: Int): Int {
            val pr = (p shr 16 and 0xFF).toFloat(); val pg = (p shr 8 and 0xFF).toFloat(); val pb = (p and 0xFF).toFloat()
            var a = 0; var ad = Float.MAX_VALUE
            for (i in keys.indices) {
                val d = d2(keys[i].first, pr, pg, pb)
                if (d < ad) { ad = d; a = i }
            }
            if (ad <= 3f * 4 * 4) return keys[a].second
            var bi = -1; var bj = -1; var bd = Float.MAX_VALUE; var bt = 0f
            for (i in keys.indices) for (j in i + 1 until keys.size) {
                val ar = (keys[i].first shr 16 and 0xFF).toFloat(); val ag = (keys[i].first shr 8 and 0xFF).toFloat(); val ab = (keys[i].first and 0xFF).toFloat()
                val vx = (keys[j].first shr 16 and 0xFF) - ar; val vy = (keys[j].first shr 8 and 0xFF) - ag; val vz = (keys[j].first and 0xFF) - ab
                val l2 = vx * vx + vy * vy + vz * vz
                if (l2 == 0f) continue
                val t = (((pr - ar) * vx + (pg - ag) * vy + (pb - ab) * vz) / l2).coerceIn(0f, 1f)
                val ex = ar + vx * t - pr; val ey = ag + vy * t - pg; val ez = ab + vz * t - pb
                val d = ex * ex + ey * ey + ez * ez
                if (d < bd) { bd = d; bi = i; bj = j; bt = t }
            }
            if (bi < 0 || bd > 20f * 20f) return keys[a].second
            val ci = keys[bi].second; val cj = keys[bj].second
            if (bt in 0.25f..0.75f) {
                val pair = setOf(ci, cj)
                if (Cls.GROUND in pair && pair.any(Cls::isRoad)) return Cls.ROAD_EDGE
                if (Cls.GROUND in pair && pair.any(Cls::isBuilding)) return Cls.BLD_EDGE
            }
            return if (bt < 0.5f) ci else cj
        }

        private fun d2(c: Int, r: Float, g: Float, b: Float): Float {
            val dr = (c shr 16 and 0xFF) - r; val dg = (c shr 8 and 0xFF) - g; val db = (c and 0xFF) - b
            return dr * dr + dg * dg + db * db
        }
    }

    /**
     * 楼块掩膜（[Buildings.mask]）标进类别：楼顶（粉色的特殊楼另一类）；楼侧按暗度分亮、中、暗三层（以前 256 级，
     * 仪表上三层之间双线性过渡）；楼边半透明的像素：大半是楼的算楼，一半上下的算楼边过渡，少半的不动。
     * [with] 开楼块的截图，用来认特殊楼
     */
    fun paintCls(cls: ByteArray, m: Buildings.Mask, with: IntArray) {
        require(cls.size == m.alpha.size && with.size == cls.size)
        for (i in cls.indices) {
            val a = m.alpha[i].toInt() and 0xFF
            if (a == 0) continue
            val dk = m.dark[i].toInt() and 0xFF
            val c = when {
                dk == 0 -> if (pinkish(with[i])) Cls.ROOF_SP else Cls.ROOF
                dk < SIDE_LIT_MAX -> Cls.SIDE_LIT
                dk < SIDE_MID_MAX -> Cls.SIDE_MID
                else -> Cls.SIDE_DARK
            }
            when {
                a >= 192 -> cls[i] = c.toByte()
                a >= 64 -> cls[i] = Cls.BLD_EDGE.toByte()
            }
        }
    }
    // ---- 混色（fmt 3）----

    /**
     * 一个像素的混色码：类 a、类 b、b 占的比例 q（0–[Q] 级）。纯色是 a == b、q == 0。
     * 码 = a | b << 4 | q << 8，a ≤ b（q 跟着翻过来），同一种混法只有一个码
     */
    object Mix {
        const val Q = 16
        fun pure(c: Int) = c or (c shl 4)
        fun of(a: Int, b: Int, q: Int): Int = when {
            a == b || q <= 0 -> pure(a)
            q >= Q -> pure(b)
            a < b -> a or (b shl 4) or (q shl 8)
            else -> b or (a shl 4) or ((Q - q) shl 8)
        }
        fun a(m: Int) = m and 15
        fun b(m: Int) = m shr 4 and 15
        fun q(m: Int) = m shr 8
        /** 占比多的那一类 */
        fun main(m: Int) = if (q(m) * 2 <= Q) a(m) else b(m)
    }

    /**
     * 截图分混色（[Classify] 的混色版）：离某个源色很近的是纯色；否则找最近的源色线段 a–b，按投影位置 t 记成「a、b、t」，
     * t 量化成 [Mix.Q] 级。不再把过渡像素硬归到某一类，仪表按表盘颜色重新混出来，边缘和高德原图一样平滑
     */
    class ClassifyMix(guessBuildings: Boolean = true) {
        private val keys = CLS_KEYS.filter { guessBuildings || !Cls.isBuilding(it.second) }
        private val cache = HashMap<Int, Int>()

        fun map(rgb: Int): Int = cache.getOrPut(rgb and 0xFFFFFF) { compute(rgb and 0xFFFFFF) }

        fun apply(argb: IntArray): IntArray = IntArray(argb.size) { map(argb[it]) }

        private fun compute(p: Int): Int {
            val pr = (p shr 16 and 0xFF).toFloat(); val pg = (p shr 8 and 0xFF).toFloat(); val pb = (p and 0xFF).toFloat()
            var a = 0; var ad = Float.MAX_VALUE
            for (i in keys.indices) {
                val c = keys[i].first
                val dr = (c shr 16 and 0xFF) - pr; val dg = (c shr 8 and 0xFF) - pg; val db = (c and 0xFF) - pb
                val d = dr * dr + dg * dg + db * db
                if (d < ad) { ad = d; a = i }
            }
            if (ad <= 3f * 2 * 2) return Mix.pure(keys[a].second)
            var bi = -1; var bj = -1; var bd = Float.MAX_VALUE; var bt = 0f
            for (i in keys.indices) for (j in i + 1 until keys.size) {
                val ar = (keys[i].first shr 16 and 0xFF).toFloat(); val ag = (keys[i].first shr 8 and 0xFF).toFloat(); val ab = (keys[i].first and 0xFF).toFloat()
                val vx = (keys[j].first shr 16 and 0xFF) - ar; val vy = (keys[j].first shr 8 and 0xFF) - ag; val vz = (keys[j].first and 0xFF) - ab
                val l2 = vx * vx + vy * vy + vz * vz
                if (l2 == 0f) continue
                val t = (((pr - ar) * vx + (pg - ag) * vy + (pb - ab) * vz) / l2).coerceIn(0f, 1f)
                val ex = ar + vx * t - pr; val ey = ag + vy * t - pg; val ez = ab + vz * t - pb
                val d = ex * ex + ey * ey + ez * ez
                if (d < bd) { bd = d; bi = i; bj = j; bt = t }
            }
            if (bi < 0 || bd > 20f * 20f) return Mix.pure(keys[a].second)
            return Mix.of(keys[bi].second, keys[bj].second, (bt * Mix.Q).roundToInt())
        }
    }

    /**
     * 楼块掩膜标进混色（[paintCls] 的混色版）：楼的类别同 [paintCls]；楼边半透明的像素记成「底下那类、楼、覆盖比例」，
     * 不再分「算楼 / 楼边 / 不动」三档
     */
    fun paintMix(mix: IntArray, m: Buildings.Mask, with: IntArray) {
        require(mix.size == m.alpha.size && with.size == mix.size)
        for (i in mix.indices) {
            val a = m.alpha[i].toInt() and 0xFF
            if (a == 0) continue
            val dk = m.dark[i].toInt() and 0xFF
            val c = when {
                dk == 0 -> if (pinkish(with[i])) Cls.ROOF_SP else Cls.ROOF
                dk < SIDE_LIT_MAX -> Cls.SIDE_LIT
                dk < SIDE_MID_MAX -> Cls.SIDE_MID
                else -> Cls.SIDE_DARK
            }
            mix[i] = Mix.of(Mix.main(mix[i]), c, (a * Mix.Q + 127) / 255)
        }
    }

    /**
     * 一帧的混色表：[table] 每条 2 字节（低字节 a | b << 4，高字节 t，0–255 是 b 的比例，同固件 mapfc_mix_pal），
     * [idx] 每像素一个下标（按行）。用到的组合超过 256 种时比例分级减半再试（16 → 8 → 4 → 2 → 1 级，1 级就只剩纯色）
     */
    class MixTable(val table: IntArray, val idx: ByteArray)

    fun mixTable(mix: IntArray): MixTable {
        var levels = Mix.Q
        while (true) {
            val code = HashMap<Int, Int>()
            val keyOf = IntArray(mix.size)
            for (i in mix.indices) {
                val m = mix[i]
                val q = (Mix.q(m) * levels + Mix.Q / 2) / Mix.Q   // 0..levels
                val k = Mix.of(Mix.a(m), Mix.b(m), q * Mix.Q / levels)
                keyOf[i] = k
                if (!code.containsKey(k)) code[k] = code.size
            }
            if (code.size <= 256 || levels == 1) {
                val table = IntArray(code.size)
                code.forEach { (k, i) -> table[i] = (Mix.a(k) or (Mix.b(k) shl 4)) or ((Mix.q(k) * 256 / Mix.Q).coerceAtMost(255) shl 8) }
                return MixTable(table, ByteArray(mix.size) { code[keyOf[it]]!!.toByte() })
            }
            levels /= 2
        }
    }

    /** 楼侧暗度（0–255）分层：小于它算亮面、中间；其余暗面。仪表调色板里亮面、中间、暗面是往背光色混 1/2、3/4、1 */
    const val SIDE_LIT_MAX = 160
    const val SIDE_MID_MAX = 224

    /** 高德特殊楼的楼顶是粉的（#EEDEE5）：红比蓝多 */
    private fun pinkish(c: Int) = (c shr 16 and 0xFF) > (c and 0xFF) + 4

    /**
     * 视角号（fmt 2 帧头里的 tok）：只算决定出图视角的那几项，不算颜色，换配色不变，仪表比这个决定帧能不能用。
     * 同固件 s3ext_mapstyle_gtok："x,y,w,h,圆裁半径,车x,车y,米每像素x100,路线宽,描边宽,走过宽,标志" 的 16 位 FNV-1a，0 换成 1
     */
    fun gtok(s: GateIn.MapStyle): Int {
        val body = listOf(s.x, s.y, s.w, s.h, s.clipR, s.carX, s.carY, s.mPxX100, s.routeW, s.edgeW, s.passedW, s.flags).joinToString(",")
        var h = 0x811C9DC5.toInt()
        for (c in body.toByteArray(Charsets.US_ASCII)) h = (h xor (c.toInt() and 0xFF)) * 16777619
        val t = (h xor (h ushr 16)) and 0xFFFF
        return if (t == 0) 1 else t
    }

    /**
     * 每像素 4 位，按仪表的分块顺序排（同固件 mapfc_tile_off）：先按 16 行一条带，带里按 16 列一块，块里按行；最右一块、
     * 最下一条带可能不满。第 k 个像素在第 k/2 字节，k 为偶数的在低 4 位。仪表解压后直接就是内存布局，不用重排
     */
    fun pack4(cls: ByteArray, w: Int, h: Int): ByteArray {
        require(cls.size == w * h)
        val out = ByteArray((w * h + 1) / 2)
        for (v in 0 until h) for (u in 0 until w) {
            val o = tileOff(w, h, u, v)
            val c = cls[v * w + u].toInt() and 15
            out[o shr 1] = (out[o shr 1].toInt() or (c shl ((o and 1) * 4))).toByte()
        }
        return out
    }

    /** 每像素 8 位，按仪表的分块顺序排（同 [pack4]，一个像素一字节） */
    fun pack8(idx: ByteArray, w: Int, h: Int): ByteArray {
        require(idx.size == w * h)
        val out = ByteArray(w * h)
        for (v in 0 until h) for (u in 0 until w) out[tileOff(w, h, u, v)] = idx[v * w + u]
        return out
    }

    /** 分块布局里 (u, v) 的位置（同固件 mapfc_tile_off） */
    fun tileOff(w: Int, h: Int, u: Int, v: Int): Int {
        val ub = u and 15.inv(); val vb = v and 15.inv()
        val tw = minOf(w - ub, 16); val bh = minOf(h - vb, 16)
        return vb * w + ub * bh + (v and 15) * tw + (u and 15)
    }

    // ---- 量化 ----

    /** [pal] RGB565，[idx] 每像素一个下标 */
    class Indexed(val pal: IntArray, val idx: ByteArray)

    private fun to565(c: Int): Int {
        val r = ((c shr 16 and 0xFF) * 31 + 127) / 255; val g = ((c shr 8 and 0xFF) * 63 + 127) / 255; val b = ((c and 0xFF) * 31 + 127) / 255
        return (r shl 11) or (g shl 5) or b
    }

    private fun d565(a: Int, b: Int): Int {
        val dr = ((a shr 11) - (b shr 11)) * 2; val dg = ((a shr 5 and 0x3F) - (b shr 5 and 0x3F)); val db = ((a and 0x1F) - (b and 0x1F)) * 2
        return dr * dr + dg * dg + db * db
    }

    /** 先换成 RGB565（屏就是 565，自己四舍五入、不抖动），出现最多的 256 种当调色板，其余的找最近的 */
    fun quantize(argb: IntArray): Indexed {
        val q = IntArray(argb.size) { to565(argb[it]) }
        val count = IntArray(65536)
        q.forEach { count[it]++ }
        val used = (0 until 65536).filter { count[it] > 0 }.sortedByDescending { count[it] }
        val pal = used.take(256).toIntArray()
        val map = IntArray(65536) { -1 }
        pal.forEachIndexed { i, c -> map[c] = i }
        val idx = ByteArray(q.size)
        for (i in q.indices) {
            var m = map[q[i]]
            if (m < 0) {
                var bd = Int.MAX_VALUE
                for (j in pal.indices) { val d = d565(q[i], pal[j]); if (d < bd) { bd = d; m = j } }
                map[q[i]] = m
            }
            idx[i] = m.toByte()
        }
        return Indexed(pal, idx)
    }

    // ---- 载荷 ----

    /** 帧头里除了图片以外的东西（协议 2.15 type 5） */
    data class Meta(
        val tok: Int, val frame: Int, val xDm: Long, val yDm: Long, val lat: Double, val lon: Double, val bearing: Double,
        val mmX: Int, val mmY: Int, val zoom: Float, val tilt: Int, val route: Boolean, val geo: Geo,
    )

    fun payload(m: Meta, img: Indexed): ByteArray {
        require(img.idx.size == m.geo.w * m.geo.h && img.pal.size in 1..256)
        val o = ByteArrayOutputStream()
        header(o, m, FMT_IDX8_DEFLATE, m.tok, img.pal.size)
        img.pal.forEach { o.write(it and 0xFF); o.write(it shr 8 and 0xFF) }
        deflate(o, img.idx)
        return o.toByteArray()
    }

    /**
     * fmt 2 载荷：44 字节头（tok = 视角号 [gtok]，颜色数一栏 = 类别数 16）+ raw deflate 的 4 位类别（[pack4]），不带调色板。
     * [cls] 每像素一个类别，按行
     */
    fun payload4(m: Meta, gtok: Int, cls: ByteArray): ByteArray {
        require(cls.size == m.geo.w * m.geo.h)
        val o = ByteArrayOutputStream()
        header(o, m, FMT_CLS4_DEFLATE, gtok, Cls.N)
        deflate(o, pack4(cls, m.geo.w, m.geo.h))
        return o.toByteArray()
    }

    /**
     * fmt 3 载荷：44 字节头（tok = 视角号 [gtok]，颜色数一栏 = 混色表条数）+ 混色表（每条 2 字节）+ raw deflate 的 8 位下标（[pack8]）
     */
    fun payload8(m: Meta, gtok: Int, t: MixTable): ByteArray {
        require(t.idx.size == m.geo.w * m.geo.h && t.table.size in 1..256)
        val o = ByteArrayOutputStream()
        header(o, m, FMT_MIX8_DEFLATE, gtok, t.table.size)
        t.table.forEach { o.write(it and 0xFF); o.write(it shr 8 and 0xFF) }
        deflate(o, pack8(t.idx, m.geo.w, m.geo.h))
        return o.toByteArray()
    }

    private fun header(o: ByteArrayOutputStream, m: Meta, fmt: Int, tok: Int, ncol: Int) {
        fun u8(v: Int) = o.write(v and 0xFF)
        fun u16(v: Int) { u8(v); u8(v shr 8) }
        fun i32(v: Int) { u16(v); u16(v shr 16) }
        u8(HDR); u8(fmt); u16(tok); u16(m.frame)
        i32(m.xDm.toInt()); i32(m.yDm.toInt())
        i32((m.lat * 1e7).roundToInt()); i32((m.lon * 1e7).roundToInt())
        u16(((m.bearing % 360 + 360) % 360 * 10).roundToInt() % 3600)
        u16(m.mmX.coerceIn(1, 0xFFFF)); u16(m.mmY.coerceIn(1, 0xFFFF)); u16((m.zoom * 100).roundToInt())
        u8(m.tilt); u8(if (m.route) 1 else 0)
        u16(m.geo.w); u16(m.geo.h); u16(m.geo.au); u16(m.geo.av)
        u16(ncol); u16(0)
    }

    private fun deflate(o: ByteArrayOutputStream, data: ByteArray) {
        val d = Deflater(9, true)
        d.setInput(data); d.finish()
        val buf = ByteArray(64 * 1024)
        while (!d.finished()) { val n = d.deflate(buf); o.write(buf, 0, n) }
        d.end()
    }

    // ---- 什么时候出新帧 ----

    enum class Why { FIRST, STYLE, ROUTE, MOVED, TURNED, TIMER }

    /**
     * 照 OpenRide 的出帧触发（ANDROID.md 7.1）：没帧、样式变了（换表盘或配色，G,MS）、路线变了、离上一帧锚点超过 [moveM]、
     * 朝向差超过 [turnDeg]、距上一帧 [timerMs]（仪表 30 秒没新帧就回退四色，静止时也要续上）。倾斜视角的两帧之间仪表只能近似地平移旋转，
     * 阈值收紧。纯逻辑，时间、位置由调用方给（位置是 `#p` 平面坐标，米）。
     *
     * 提前量（A10）：一帧从出图到仪表收齐要「建图 + 传输」那么久（[lead]，按实测滑动平均）。移动、转向按「新帧到达时」车会在哪、
     * 朝哪判断（车速 × 提前量、实测转向角速度 × 提前量），新帧的锚点也放在那儿（[aheadM]），到达时车正好在图中间附近。
     */
    class Planner(private val timerMs: Long = 15_000) {
        private var tok = 0; private var route = -1; private var x = 0.0; private var y = 0.0; private var brg = 0.0; private var at = Long.MIN_VALUE
        // 实测：一帧建图 + 传输用时（毫秒，滑动平均）；转向角速度（度/秒）
        private var leadMs = -1.0
        private var lastBrg = 0.0; private var lastAt = Long.MIN_VALUE; private var yawRate = 0.0

        fun moveM(s: GateIn.MapStyle, sp: Spec) = s.mPxX100 / 100.0 * MARGIN * (if (sp.tilt > 0) 0.45 else 0.7)
        fun turnDeg(sp: Spec) = if (sp.tilt > 0) 8.0 else 15.0

        /** 一帧从开始出图到仪表收齐估计要多久（毫秒）：没测到时按 [DEFAULT_BUILD_MS] + [DEFAULT_BYTES] ÷ [DEFAULT_RATE] */
        fun lead(): Long = (if (leadMs < 0) DEFAULT_BUILD_MS + DEFAULT_BYTES * 1000.0 / DEFAULT_RATE else leadMs).toLong()

        /** 一帧实测：建图 [buildMs]，传输 [transferMs]（字节数 ÷ 实测链路速度） */
        fun took(buildMs: Long, transferMs: Long) {
            val v = (buildMs + transferMs).toDouble().coerceIn(100.0, 20_000.0)
            leadMs = if (leadMs < 0) v else leadMs * 0.7 + v * 0.3
        }

        /** 新帧的锚点该放在车前方多少米：到达那一刻车的位置（车速 × 提前量），最多 [MAX_AHEAD_M] */
        fun aheadM(speedMps: Double): Double = (speedMps.coerceAtLeast(0.0) * lead() / 1000.0).coerceAtMost(MAX_AHEAD_M)

        /** [key]：样式变了才要新帧的那个号。fmt 1 是样式号（换配色也要重出），fmt 2 是视角号 [gtok]（换配色不用重出） */
        fun due(s: GateIn.MapStyle, sp: Spec, routeVer: Int, px: Double, py: Double, bearing: Double, now: Long, speedMps: Double = 0.0,
                key: Int = s.tok): Why? {
            observe(bearing, now)
            if (at == Long.MIN_VALUE) return Why.FIRST
            if (key != tok) return Why.STYLE
            if (routeVer != route) return Why.ROUTE
            // 新帧到达时车的位置、朝向
            val a = aheadM(speedMps); val b = bearing * PI / 180
            val fx = px + a * sin(b); val fy = py + a * cos(b)
            val fb = bearing + yawRate * lead() / 1000.0
            return when {
                sqrt((fx - x) * (fx - x) + (fy - y) * (fy - y)) > moveM(s, sp) -> Why.MOVED
                angle(fb, brg) > turnDeg(sp) -> Why.TURNED
                now - at >= timerMs -> Why.TIMER
                else -> null
            }
        }

        /** 发出去的那帧的锚点（[px]、[py] 是锚点位置，已经含提前量）和朝向 */
        fun sent(s: GateIn.MapStyle, routeVer: Int, px: Double, py: Double, bearing: Double, now: Long, key: Int = s.tok) {
            tok = key; route = routeVer; x = px; y = py; brg = bearing; at = now
        }

        /** 断开、仪表离开地图表盘：下次从头（实测的提前量留着） */
        fun reset() { at = Long.MIN_VALUE }

        private fun observe(bearing: Double, now: Long) {
            if (lastAt != Long.MIN_VALUE && now > lastAt) {
                val dt = (now - lastAt) / 1000.0
                val r = (((bearing - lastBrg) % 360 + 540) % 360 - 180) / dt
                // 定位一秒一次，转向角速度平滑一下；超过 60 度/秒的当跳变（掉头、定位乱跳）不算
                if (dt <= 3.0 && abs(r) <= 60.0) yawRate = yawRate * 0.5 + r * 0.5 else yawRate = 0.0
            }
            if (now != lastAt) { lastBrg = bearing; lastAt = now }
        }

        private fun angle(a: Double, b: Double) = abs(((a - b) % 360 + 540) % 360 - 180)

        companion object {
            /** 没实测时的估计：建图 0.6 s、一帧约 20 KB（模拟器 fc_*.log 实测量级），链路 12 KB/s（A10 定的默认值） */
            const val DEFAULT_BUILD_MS = 600.0
            const val DEFAULT_BYTES = 20_000.0
            const val DEFAULT_RATE = 12_000.0
            const val MAX_AHEAD_M = 80.0
        }
    }
}
