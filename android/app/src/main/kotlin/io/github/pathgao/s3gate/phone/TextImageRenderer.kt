package io.github.pathgao.s3gate.phone

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Typeface
import android.text.TextPaint
import android.text.TextUtils
import io.github.pathgao.s3gate.core.gate.img.Gray4
import io.github.pathgao.s3gate.core.gate.proto.MotoNav
import io.github.pathgao.s3gate.core.phone.NotifyRules
import kotlin.math.ceil

/**
 * 文字 → 'B' 栏的 4 位灰度图（协议 2.14 的栏宽、字号表；设计文档 6.3 的栏 12、13）。
 * 字号从大往小试，到最小号还放不下就截断加「…」；栏 13 最多两行。
 */
object TextImageRenderer {
    /**
     * 一栏的画法：最宽 [maxW] 像素，字号 [big] → [small]，最多 [lines] 行，[bold] 粗体，[stroke] 粗体上再描一圈（像素，更粗），
     * [road] = 按 [roadLines] 的规则断两行、每行居中（C59 路名）
     */
    data class Style(val maxW: Int, val big: Float, val small: Float, val lines: Int = 1, val bold: Boolean = false,
                     val stroke: Float = 0f, val road: Boolean = false)

    /** C59 路口放大（car_junction）的编号：它的路名栏单独画 */
    const val JUNCTION = "C59"

    /**
     * C59 顶部路名（用户 2026-12-07 圈注「大字，粗一些」）：34 号粗体再描 1.2 像素，只发路名。
     * 仪表把图顶边放在 y=50、四角要在半径 200 的圆里（uk.c timg_place，放不下就缩小）：顶边那里圆宽约 161 像素，所以最宽 160；
     * 图往下长，两行（约 84 像素高）底边在 y≈134，比顶边离圆心近，四角照样在圆里。长路名分两行（[roadLines]），最小 26 号
     */
    private val JUNCTION_ROAD = Style(160, 34f, 26f, lines = 2, bold = true, stroke = 1.2f, road = true)

    /** [slot] 在表盘 [dial]（编号，如 C59；null = 不知道）上的画法。只有 C59 的路名栏不一样，其余表盘照协议的表 */
    fun style(slot: Int, dial: String? = null): Style =
        if (slot == MotoNav.Slot.ROAD && dial == JUNCTION) JUNCTION_ROAD else style(slot)

    /**
     * C59 的路名栏只画路名：去掉「进入 」「沿 … 直行」（动作在表盘下面板上有），再去掉行政区前缀（[dropAdmin]），
     * 放不下才在末尾截断。别的表盘原样
     */
    fun text(slot: Int, dial: String?, text: String): String {
        if (slot != MotoNav.Slot.ROAD || dial != JUNCTION) return text
        val t = text.trim()
        val road = when {
            t.startsWith("进入 ") -> t.removePrefix("进入 ").trim()
            t.startsWith("沿 ") && t.endsWith(" 直行") -> t.removePrefix("沿 ").removeSuffix(" 直行").trim()
            else -> t
        }.ifEmpty { t }
        return dropAdmin(road)
    }

    // 行政区前缀：2–8 个字、以省、自治区、特别行政区、自治州、地区、盟、市、区、县、旗结尾
    private val ADMIN = Regex("^(.{1,7}?(?:特别行政区|自治区|自治州|地区|省|盟|市|区|县|旗))")

    /**
     * 高德有时给「北京市海淀区中关村南大街辅路」这样带行政区的全称，截断后只剩「北京市…」。从头一段一段去掉行政区前缀
     * （[ADMIN]：2–8 个字，以省、市、区、县等结尾），每去一段都要求剩下的至少 3 个字，
     * 防止把「新区大道」「市府路」这类路名本身切掉。剩下的才交给截断
     */
    fun dropAdmin(name: String): String {
        var s = name.trim()
        while (true) {
            val m = ADMIN.find(s) ?: break
            val rest = s.substring(m.value.length).trim()
            if (rest.length < 3) break
            s = rest
        }
        return s
    }

    /** 路名里表示「这是一条路」的词，长的排前面（「大街」先于「街」）。两行时优先在这些词后面断开 */
    private val ROAD_WORDS = listOf("大道", "大街", "公路", "高速", "隧道", "胡同", "路", "街", "道", "巷", "桥", "环", "线", "弄")

    /**
     * C59 路名分行（用户 2026-12-07 选 O3）。[width] 量一段字在字号 size 下多宽（含描边），[maxW] 最宽。返回 字号 和 一或两行：
     * 1. 34 号（[sizes] 第一个）一行放得下就一行。
     * 2. 否则分两行，两行同一个字号。断点先看「路」「街」「大道」这类词（[ROAD_WORDS]）后面：
     *    这样的断点在 34–26 号里有一个字号能让两行都放下，就用它（几个都行取字号最大的，再取两行字数最接近的），
     *    例如「中关村南大街 / 辅路」（26 号），宁可字小一点也不把「大街」拆到第二行。
     *    没有这样的断点：从 34 号起逐级（每次 1 号）往下试到 26 号，第一个有断点能让两行都放下的字号就用它，
     *    断点挑两行字数最接近的，一样接近取第一行长的。英文字母、数字中间不断（「G6」「318」不拆）。
     * 3. 26 号两行还放不下：第一行放尽量多的字（同样不拆字母数字），第二行是剩下的、末尾截断加「…」。
     */
    fun roadLines(name: String, maxW: Int, sizes: List<Float>, width: (String, Float) -> Float): Pair<Float, List<String>> {
        val s = name.trim()
        val big = sizes.first()
        if (width(s, big) <= maxW || s.length < 2) return big to listOf(ellipsis(s, big, maxW, width))
        val cuts = (1 until s.length).filter { !(s[it - 1].isAsciiAlnum() && s[it].isAsciiAlnum()) }
        fun fits(i: Int, size: Float) = width(s.substring(0, i).trim(), size) <= maxW && width(s.substring(i).trim(), size) <= maxW
        val road = cuts.filter { i -> ROAD_WORDS.any { s.substring(0, i).endsWith(it) } }
        road.mapNotNull { i -> sizes.firstOrNull { fits(i, it) }?.let { i to it } }
            .maxWithOrNull(compareBy<Pair<Int, Float>>({ it.second }, { -kotlin.math.abs(s.length - 2 * it.first) }, { it.first }))
            ?.let { (i, size) -> return size to listOf(s.substring(0, i).trim(), s.substring(i).trim()) }
        for (size in sizes) {
            val pick = cuts.filter { fits(it, size) }
                .minWithOrNull(compareBy<Int>({ kotlin.math.abs(s.length - 2 * it) }, { -it })) ?: continue
            return size to listOf(s.substring(0, pick).trim(), s.substring(pick).trim())
        }
        val small = sizes.last()
        val cut = cuts.lastOrNull { width(s.substring(0, it).trim(), small) <= maxW } ?: return small to listOf(ellipsis(s, small, maxW, width))
        return small to listOf(s.substring(0, cut).trim(), ellipsis(s.substring(cut).trim(), small, maxW, width))
    }

    private fun Char.isAsciiAlnum() = this in 'a'..'z' || this in 'A'..'Z' || this in '0'..'9'

    /** 放不下就从末尾去字、加「…」 */
    private fun ellipsis(s: String, size: Float, maxW: Int, width: (String, Float) -> Float): String {
        if (width(s, size) <= maxW) return s
        var n = s.length
        while (n > 0 && width(s.substring(0, n).trimEnd() + "…", size) > maxW) n--
        return s.substring(0, n).trimEnd() + "…"
    }

    /** 路名栏发 26 号字，自行车表盘自己缩到约 77% 和动作字一样高 */
    fun style(slot: Int): Style = when (slot) {
        MotoNav.Slot.ROAD -> Style(290, 26f, 18f, bold = true)
        MotoNav.Slot.BOTTOM -> Style(240, 19f, 15f)
        MotoNav.Slot.CALLER -> Style(300, 46f, 24f, bold = true)
        MotoNav.Slot.WX_PLACE -> Style(330, 24f, 18f)
        MotoNav.Slot.WX_WIND -> Style(340, 24f, 18f)
        MotoNav.Slot.SONG -> Style(360, 32f, 24f, bold = true)
        MotoNav.Slot.ARTIST -> Style(360, 24f, 18f)
        MotoNav.Slot.NOTE_TITLE -> Style(330, 26f, 18f, bold = true)
        MotoNav.Slot.NOTE_BODY -> Style(360, 22f, 18f, lines = 2)
        else -> Style(330, 24f, 18f)
    }

    /** [dial]：现在仪表上的表盘编号（[style]），null 按协议的表画 */
    fun render(slot: Int, text: String, dial: String? = null): Gray4? = render(slot, text, dial, style(slot, dial))

    /** 按指定画法 [st] 画（debug 包出改前改后对比用） */
    fun render(slot: Int, text: String, dial: String?, st: Style): Gray4? {
        val p = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.WHITE
            typeface = if (st.bold) Typeface.DEFAULT_BOLD else Typeface.DEFAULT
            if (st.stroke > 0f) { style = Paint.Style.FILL_AND_STROKE; strokeWidth = st.stroke; strokeJoin = Paint.Join.ROUND }
        }
        val clean = TextImageRenderer.text(slot, dial, text).replace(Regex("\\s+"), " ").trim()
        if (clean.isEmpty()) return null
        var size = st.big
        var lines: List<String>
        val pad0 = ceil(st.stroke / 2).toInt()
        if (st.road) {
            val sizes = generateSequence(st.big) { it - 1f }.takeWhile { it >= st.small }.toList()
            val r = roadLines(clean, st.maxW, sizes) { t, sz -> p.textSize = sz; p.measureText(t) + 2 * pad0 }
            size = r.first
            lines = r.second
            p.textSize = size
        } else while (true) {
            p.textSize = size
            lines = layout(clean, p, st)
            val fits = lines.all { p.measureText(it) <= st.maxW } && !lines.last().endsWith("…")
            if (fits || size <= st.small) break
            size -= 1f
        }
        val fm = p.fontMetrics
        val pad = ceil(st.stroke / 2).toInt()   // 描边往外多出的
        val lineH = ceil(fm.descent - fm.ascent).toInt() + 2 * pad
        val w = lines.maxOf { ceil(p.measureText(it)).toInt() + 2 * pad }.coerceIn(1, st.maxW)
        val h = (lineH * lines.size).coerceIn(1, 255)
        val bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ALPHA_8)
        val c = Canvas(bmp)
        lines.forEachIndexed { i, s ->
            val x = if (st.road) (w - p.measureText(s)) / 2 else pad.toFloat()   // C59 两行各自居中
            c.drawText(s, x, i * lineH + pad - fm.ascent, p)
        }
        val a = IntArray(w * h)
        val px = IntArray(w * h)
        bmp.getPixels(px, 0, w, 0, 0, w, h)
        for (i in a.indices) a[i] = px[i] ushr 24
        bmp.recycle()
        return Gray4.pack(w, h, a)
    }

    private fun layout(s: String, p: TextPaint, st: Style): List<String> {
        val maxW = st.maxW - 2 * ceil(st.stroke / 2).toInt()   // 留出描边
        if (st.lines == 1 || p.measureText(s) <= maxW) return listOf(ell(s, p, maxW))
        val two = NotifyRules.twoLines(s) { p.measureText(it) <= st.maxW }
        return two.split('\n').take(st.lines).let { ls -> ls.dropLast(1) + ell(ls.last(), p, st.maxW) }
    }

    private fun ell(s: String, p: TextPaint, w: Int) = TextUtils.ellipsize(s, p, w.toFloat(), TextUtils.TruncateAt.END).toString()
}
