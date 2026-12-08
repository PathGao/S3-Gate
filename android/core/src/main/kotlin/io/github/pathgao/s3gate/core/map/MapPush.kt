package io.github.pathgao.s3gate.core.map

import io.github.pathgao.s3gate.core.gate.bulk.Bulk
import io.github.pathgao.s3gate.core.geo.PosFrame
import io.github.pathgao.s3gate.core.nav.LatLon
import kotlin.math.roundToInt

/**
 * 地图推送的纯函数部分（B5，协议 2.15 type 2、3）：路线、底图都换到 `#p` 的同一坐标系（米），坐标一律 WGS-84。
 * 出图（高德虚拟屏）在 App 的 MapFeeder，这里只管「一张 ARGB 图 → 四类像素 → type 3 载荷」和「路线点 → type 2 载荷」。
 */
object MapPush {
    /** 路线（WGS-84）→ type 2 载荷；红绿灯按离路线最近的段号、段内比例 */
    fun route(frame: PosFrame, pts: List<LatLon>, lights: List<LatLon>): ByteArray? {
        if (pts.isEmpty()) return null
        val xy = Bulk.simplify(pts.map { m(frame, it) })
        val ls = lights.mapNotNull { l ->
            val p = m(frame, l)
            var best = -1; var bestD = Double.MAX_VALUE; var bestF = 0.0
            for (i in 0 until xy.size - 1) {
                val (ax, ay) = xy[i]; val (bx, by) = xy[i + 1]
                val dx = (bx - ax).toDouble(); val dy = (by - ay).toDouble()
                val len2 = dx * dx + dy * dy
                val f = if (len2 == 0.0) 0.0 else (((p.first - ax) * dx + (p.second - ay) * dy) / len2).coerceIn(0.0, 1.0)
                val ex = ax + f * dx - p.first; val ey = ay + f * dy - p.second
                val d = ex * ex + ey * ey
                if (d < bestD) { bestD = d; best = i; bestF = f }
            }
            if (best < 0 || bestD > 50.0 * 50.0) null else Bulk.RouteLight(p.first, p.second, best, (bestF * 255).roundToInt())
        }.take(600)
        return Bulk.route(frame.id, xy, ls)
    }

    /**
     * 原路线（WGS-84）→ type 4 载荷（G16）：抽稀到 [Bulk.GHOST_PTS] 以内（留出跨 30 km 插点的余量）。少于 2 点返回 null
     */
    fun ghost(frame: PosFrame, pts: List<LatLon>): ByteArray? {
        if (pts.size < 2) return null
        var max = Bulk.GHOST_PTS - 100
        while (true) {
            val xy = Bulk.simplify(pts.map { m(frame, it) }, max)
            if (xy.size < 2) return null
            val r = runCatching { Bulk.ghost(frame.id, xy) }.getOrNull()
            if (r != null) return r
            max /= 2
            if (max < 10) return null
        }
    }

    private fun m(frame: PosFrame, p: LatLon): Pair<Int, Int> {
        val (x, y) = frame.project(p.lat, p.lon)
        return (x / 10).toInt() to (y / 10).toInt()
    }

    /**
     * 高德截图 → 四类像素（0 街区 1 道路 2 绿地 3 水面）。现在出图用普通地图 + 控制台自定义样式（关了全部标注，模拟器取样
     * 2026-12-07，debug 包的 cache/map_raw_*.png）：水面 #82DCFA，绿地 #AAED95，街区 #EBF3FA，道路 #C4D2DC / #D0DFE8。
     * 样式文件没接上时出的是默认普通样式，颜色同下面「标准样式」。以前用过的导航样式（MAP_TYPE_NAVI）：水面 #ADDCF4，绿地 #D5E9E6 / #D2E7DF / #D0E5DC（很淡，绿只比红高 20 左右），街区 #DFEBF7，
     * 道路按等级 #ABC2D2 / #BACDDC / #C7D9E9，路边有白描边。标准样式（静态图退路）的颜色也认：水面 #80DFFF，绿地 #AAED95，
     * 街区 #E9F1F7 / #E1EEF7（浅蓝灰，不能按「偏蓝 = 水」分），道路 #D0DDE9 / #C2D0D9、白色或黄 / 橙色。真机要再对一次（B5.md 要真机验 3）
     */
    fun classify(argb: Int): Int {
        val r = argb shr 16 and 0xFF; val g = argb shr 8 and 0xFF; val b = argb and 0xFF
        val mx = maxOf(r, g, b); val mn = minOf(r, g, b)
        val sat = if (mx == 0) 0 else (mx - mn) * 255 / mx
        return when {
            isWater(r, g, b) -> Bulk.Px.WATER
            g > r + 25 && g > b + 25 -> Bulk.Px.GREEN
            g >= r + 12 && g + 4 >= b && mx >= 200 -> Bulk.Px.GREEN   // 导航样式的灰绿 #D5E9E6 / #D2E7DF，和白边混色的也算
            mn >= 250 -> Bulk.Px.ROAD
            sat > 60 && r >= g && g > b && mx > 200 -> Bulk.Px.ROAD
            mx - mn <= 40 && r + g + b < 3 * 227 -> Bulk.Px.ROAD
            else -> Bulk.Px.BLOCK
        }
    }

    /**
     * 字、POI 图标、地铁线、标识这类「盖在底图上的东西」：比底图任何一类都暗（最亮的通道 < 200，深色字、棕 / 蓝 / 紫图标），
     * 或者蓝比绿高得多的灰紫色（导航样式的图标底、浅色字），或者颜色很艳又不是水面、绿地、黄色道路（红、粉、紫、蓝色的字和图标，红色地铁线）
     */
    /** 水面青蓝：蓝高、红低，绿也要高（蓝色的字、图标绿只有 140 上下，不算水） */
    private fun isWater(r: Int, g: Int, b: Int) = b >= 200 && r <= b - 70 && g >= r && g >= 180

    internal fun isLabel(argb: Int): Boolean {
        val r = argb shr 16 and 0xFF; val g = argb shr 8 and 0xFF; val b = argb and 0xFF
        val mx = maxOf(r, g, b); val mn = minOf(r, g, b)
        if (mx < 200) return true
        val water = isWater(r, g, b)
        if (!water && b - g >= 24 && b - r >= 35) return true   // 导航样式的灰紫图标底、浅色字（道路的蓝只比绿高 16）
        val sat = (mx - mn) * 255 / mx
        if (sat <= 90) return false
        val green = g > r + 25 && g > b + 25
        val yellow = r >= g && g > b && g >= 150
        return !water && !green && !yellow
    }

    /**
     * 抹掉地名、POI 图标、地铁线：SDK 关了地名（showMapText(false)）截图就一直是空（B6 模拟器实测），只能出图后自己抹。
     * 1. [isLabel] 的像素向外扩 [LABEL_HALO] 像素（字的白边）标成未知，离字 [LABEL_REACH] 以内分成街区或比底色亮的（白边）也标上。
     * 2. 路名压在路上：未知像素沿横、竖、两条斜线往两边走，两边第一个碰到的已知像素都是道路，而且至少一边顺着这个方向
     *    凑够 [ROAD_ALIGN] 个道路像素（是同一条路被字盖住；另一边可以是丁字路口横着的路），就补成道路。
     * 3. 其余未知像素只从街区、绿地、水面里取最近的一类填（不从道路长出来，字旁边的路不会变宽）；四周全是路的填街区
     */
    internal fun dropLabels(argb: IntArray, w: Int, h: Int, px: ByteArray) {
        val n = w * h
        val core = BooleanArray(n) { isLabel(argb[it]) }
        val unk = core.copyOf()
        dilate(unk, w, h, LABEL_HALO)
        // 字的白边有时比 LABEL_HALO 宽（导航样式的字白边 6–8 像素）：离字 [LABEL_REACH] 以内分成街区、或者比底色还亮的也算。
        // 压在绿地、水面上的白边混了色会分成街区，不抹就成了填色的种子；真是街区的，后面会从外面的街区填回来
        dilate(core, w, h, LABEL_REACH)
        for (i in 0 until n) if (core[i] && !unk[i]) {
            val c = argb[i]
            if (px[i].toInt() == Bulk.Px.BLOCK || (c shr 16 and 0xFF) + (c shr 8 and 0xFF) + (c and 0xFF) >= HALO_SUM) unk[i] = true
        }
        // 2. 被字盖住的路接上
        val road = Bulk.Px.ROAD.toByte()
        val bridge = ArrayList<Int>()
        val dirs = intArrayOf(1, 0, 0, 1, 1, 1, 1, -1)
        for (y in 0 until h) for (x in 0 until w) {
            val i = y * w + x
            if (!unk[i]) continue
            var k = 0
            while (k < 8) {
                val dx = dirs[k]; val dy = dirs[k + 1]; k += 2
                val e1 = roadEnd(unk, px, w, h, x, y, dx, dy); val e2 = roadEnd(unk, px, w, h, x, y, -dx, -dy)
                if (e1 > 0 && e2 > 0 && e1 + e2 >= 3) { bridge.add(i); break }
            }
        }
        // 3. 其余：从非道路的已知像素一圈圈往里长（多源 BFS，8 邻）
        val q = IntArray(n); var qh = 0; var qt = 0
        val todo = unk.copyOf()
        for (i in bridge) { px[i] = road; todo[i] = false }
        for (i in 0 until n) if (!unk[i] && px[i] != road) {
            val x = i % w; val y = i / w
            var edge = false
            for (dy in -1..1) for (dx in -1..1) {
                val nx = x + dx; val ny = y + dy
                if (nx in 0 until w && ny in 0 until h && todo[ny * w + nx]) edge = true
            }
            if (edge) q[qt++] = i
        }
        while (qh < qt) {
            val i = q[qh++]; val x = i % w; val y = i / w; val c = px[i]
            for (dy in -1..1) for (dx in -1..1) {
                val nx = x + dx; val ny = y + dy
                if (nx !in 0 until w || ny !in 0 until h) continue
                val j = ny * w + nx
                if (todo[j]) { todo[j] = false; px[j] = c; q[qt++] = j }
            }
        }
        for (i in 0 until n) if (todo[i]) px[i] = Bulk.Px.BLOCK.toByte()
    }

    /**
     * 从 (x, y) 沿 (dx, dy) 走 [ROAD_SPAN] 步以内：2 = 碰到的已知像素都是道路、而且凑够 [ROAD_ALIGN] 个（中间的未知像素跳过：
     * 路名一个字一个字之间露出来的路；路一直通到图边也算）；1 = 第一个已知像素是道路，但没凑够（横穿的另一条路）；0 = 其他
     */
    private fun roadEnd(unk: BooleanArray, px: ByteArray, w: Int, h: Int, x0: Int, y0: Int, dx: Int, dy: Int): Int {
        var x = x0; var y = y0; var got = 0
        repeat(ROAD_SPAN) {
            x += dx; y += dy
            if (x !in 0 until w || y !in 0 until h) return if (got > 0) 2 else 0
            val j = y * w + x
            if (!unk[j]) {
                if (px[j].toInt() != Bulk.Px.ROAD) return if (got > 0) 1 else 0
                if (++got >= ROAD_ALIGN) return 2
            }
        }
        return if (got > 0) 1 else 0
    }

    /** 方形膨胀 r 像素（先横后竖） */
    private fun dilate(m: BooleanArray, w: Int, h: Int, r: Int) {
        val t = BooleanArray(m.size)
        for (y in 0 until h) {
            var last = -r - 1
            for (x in 0 until w) { if (m[y * w + x]) last = x; if (x - last <= r) t[y * w + x] = true }
            last = w + r + 1
            for (x in w - 1 downTo 0) { if (m[y * w + x]) last = x; if (last - x <= r) t[y * w + x] = true }
        }
        for (x in 0 until w) {
            var last = -r - 1
            for (y in 0 until h) { if (t[y * w + x]) last = y; if (y - last <= r) m[y * w + x] = true }
            last = h + r + 1
            for (y in h - 1 downTo 0) { if (t[y * w + x]) last = y; if (last - y <= r) m[y * w + x] = true }
        }
    }

    /**
     * 去噪：每一类里小于 [MIN_BLOB] 像素的连通块（4 邻）改成它四周最多的那一类（字抹完剩的碎点、水面上的虚线行政界、
     * 路口里的小块街区）；再做一遍 3×3 众数（9 个里有 5 个以上同类就跟它，抹掉一像素宽的毛刺和孤点）
     */
    internal fun denoise(px: ByteArray, w: Int, h: Int) {
        val n = w * h
        val seen = BooleanArray(n)
        val stack = IntArray(n)
        val blob = IntArray(n)
        val cnt = IntArray(4)
        for (s in 0 until n) {
            if (seen[s]) continue
            val c = px[s]
            var sp = 0; var bn = 0
            stack[sp++] = s; seen[s] = true
            while (sp > 0) {
                val i = stack[--sp]; blob[bn++] = i
                val x = i % w
                if (x > 0 && !seen[i - 1] && px[i - 1] == c) { seen[i - 1] = true; stack[sp++] = i - 1 }
                if (x < w - 1 && !seen[i + 1] && px[i + 1] == c) { seen[i + 1] = true; stack[sp++] = i + 1 }
                if (i >= w && !seen[i - w] && px[i - w] == c) { seen[i - w] = true; stack[sp++] = i - w }
                if (i < n - w && !seen[i + w] && px[i + w] == c) { seen[i + w] = true; stack[sp++] = i + w }
            }
            if (bn >= MIN_BLOB) continue
            cnt.fill(0)
            for (k in 0 until bn) {
                val i = blob[k]; val x = i % w
                if (x > 0 && px[i - 1] != c) cnt[px[i - 1].toInt()]++
                if (x < w - 1 && px[i + 1] != c) cnt[px[i + 1].toInt()]++
                if (i >= w && px[i - w] != c) cnt[px[i - w].toInt()]++
                if (i < n - w && px[i + w] != c) cnt[px[i + w].toInt()]++
            }
            val best = cnt.indices.maxBy { cnt[it] }
            if (cnt[best] > 0) for (k in 0 until bn) px[blob[k]] = best.toByte()
        }
        majority(px, w, h)
    }

    /** 3×3 众数：9 个里有 5 个以上同类就跟它（一像素宽的毛刺、孤点、两类交界上混色分错的细线） */
    internal fun majority(px: ByteArray, w: Int, h: Int) {
        val src = px.copyOf()
        val cnt = IntArray(4)
        for (y in 1 until h - 1) for (x in 1 until w - 1) {
            cnt.fill(0)
            for (dy in -1..1) for (dx in -1..1) cnt[src[(y + dy) * w + x + dx].toInt()]++
            val best = cnt.indices.maxBy { cnt[it] }
            if (cnt[best] >= 5) px[y * w + x] = best.toByte()
        }
    }

    private const val LABEL_HALO = 3
    private const val LABEL_REACH = 9
    /** 和导航样式的街区底色 #DFEBF7（和 705）差不多亮或更亮 */
    private const val HALO_SUM = 700
    private const val ROAD_SPAN = 160
    private const val ROAD_ALIGN = 32
    private const val MIN_BLOB = 48

    /** 截图 → 每像素一类：分类、抹字、去噪 */
    internal fun pixels(argb: IntArray, w: Int, h: Int): ByteArray {
        val px = ByteArray(w * h) { classify(argb[it]).toByte() }
        majority(px, w, h)   // 先抹掉两类交界上混色分错的细线（绿地里路边白描边混出来的「街区」），免得抹字时当成种子
        dropLabels(argb, w, h, px)
        denoise(px, w, h)
        return px
    }

    /**
     * 一张以 [center]（WGS-84）为中心、正北朝上、每像素 [mPerPx] 米的截图 → type 3 载荷。
     * 左上角 = 中心 - 半宽，第 0 行最北（协议 2.15）
     */
    fun raster(frame: PosFrame, center: LatLon, mPerPx: Double, w: Int, h: Int, argb: IntArray): ByteArray {
        require(argb.size == w * h)
        val (cx, cy) = frame.project(center.lat, center.lon)
        val x0 = (cx / 10.0 - w / 2.0 * mPerPx).roundToInt()
        val y0 = (cy / 10.0 + h / 2.0 * mPerPx).roundToInt()
        return Bulk.raster(frame.id, x0, y0, w, h, (mPerPx * 1000).roundToInt().coerceIn(1, 0x3FFF), pixels(argb, w, h))
    }
}
