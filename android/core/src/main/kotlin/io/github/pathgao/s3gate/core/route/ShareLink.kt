package io.github.pathgao.s3gate.core.route

import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.geo.Gcj

/** 一个有名字的点，GCJ-02 */
data class NamedPt(val name: String, val lat: Double, val lon: Double)

/**
 * 从高德分享里读出来的行程（G16）：起终点、用户在高德里加的途经点、交通方式、分享时选中的第几条、加密的原路线参数。
 * [shareParam] 只有走短链跳转拿到路线页网址时才有；要用它还原原路线得调高德网页内部接口（[OriginalRouteSource]），现在没做。
 */
data class SharedTrip(
    val from: NamedPt?,
    val to: NamedPt,
    val vias: List<NamedPt> = emptyList(),
    val mode: Mode? = null,
    val pathIdx: Int = 0,
    val shareParam: String? = null,
    /** 电动车路线：我们没有对应的算路，按自行车算并提示 */
    val elebike: Boolean = false,
)

/** 原路线从哪来。拿到了 [OriginalRoute] 才能沿路挑途经点、发 'M' type 4、算吻合度；拿不到就按起终点重新规划 */
fun interface OriginalRouteSource {
    fun load(trip: SharedTrip): Result<OriginalRoute>
}

/** 现在用的：不还原原路线（还原要调高德网页内部接口 m.amap.com/service/navigation/…，用户没批准） */
object NoOriginalRoute : OriginalRouteSource {
    const val WHY = "没有读取分享的原路线，已按起终点重新规划，路线可能和分享的不同"
    override fun load(trip: SharedTrip): Result<OriginalRoute> = Result.failure(UnsupportedOperationException(WHY))
}

/**
 * 高德分享解析（G16，纯函数，不联网）。认这几种（高德 App 和分享页里实际出现的格式，靠字段位置和参数名认）：
 * 1. 路线页网址 `…/navigation/<carmap|motormap|ridemap>/…__r=起纬,起经,起名,终纬,终经,终名,_,类型,第几条,_,_,_,shareParam,…`，
 *    跳转页里给安卓高德的 `action=shorturl&r=…` 同格式；类型 0 驾车、3 骑行、11 摩托
 * 2. `shareParam=…&saddr=经,纬,名&daddr=经,纬,名`
 * 3. 高德 App 规划链接 `amapuri://route/plan?slat&slon&sname&dlat&dlon&dname&t&dev[&vian&vialats&vialons&vianames][&rideType]`、
 *    `androidamap://route?…`，或别的网址里 `schema=` 套着它；dev=1 表示坐标是 GPS 的（WGS-84），换成 GCJ-02
 * 参数可能被网址编码了好几层，一层层解开找。
 */
object ShareLink {
    private val URL_RE = Regex("""(?:https?://[A-Za-z0-9.\-]*amap\.com/|amapuri://|androidamap://)[^\s，。、"'<>）)\]】]+""")

    /** 分享文字里第一个高德链接 */
    fun findLink(text: String?): String? = text?.let { URL_RE.find(it)?.value }

    /** 分享文字里的「从 A 到 B」，没有链接坐标时拿来填搜索框 */
    fun namesFromText(text: String?): Pair<String?, String>? {
        if (text.isNullOrBlank()) return null
        val m = Regex("""从\s*[「【"“]?(.{1,40}?)[」】"”]?\s*到\s*[「【"“]?(.{1,40}?)[」】"”]?(?=的|[，,。\s]|$)""").find(text) ?: return null
        val a = m.groupValues[1].trim().ifEmpty { null }
        val b = m.groupValues[2].trim().ifEmpty { return null }
        return (if (a == "我的位置") null else a) to b
    }

    fun parse(raw: String): SharedTrip? {
        var s = raw
        repeat(5) {
            (fromR(s) ?: fromSaddr(s) ?: fromUri(s))?.let { return it }
            val d = decode(s)
            if (d == s) return null
            s = d
        }
        return null
    }

    private fun modeOf(s: String, typeField: String?): Mode? {
        Regex("""navigation/([A-Za-z]+)/""").find(s)?.groupValues?.get(1)?.lowercase()?.let { p ->
            return when { "motor" in p -> Mode.MOTO; "ride" in p || "bike" in p -> Mode.BIKE; "car" in p || "driv" in p -> Mode.CAR; else -> null }
        }
        return when (typeField) { "0" -> Mode.CAR; "3" -> Mode.BIKE; "11" -> Mode.MOTO; else -> null }
    }

    private fun elebike(s: String) = Regex("""rideType=elebike(?:&|$|["'\s])""").containsMatchIn(s)

    private fun fromR(s: String): SharedTrip? {
        for (m in Regex("""(?:__r|[?&]r)=([^&"'\s<>]+)""").findAll(s)) {
            val f = m.groupValues[1].split(',').map { decodeAll(it) }
            if (f.size < 13) continue
            val sLat = f[0].toDoubleOrNull(); val sLon = f[1].toDoubleOrNull()
            val eLat = f[3].toDoubleOrNull(); val eLon = f[4].toDoubleOrNull()
            if (sLat == null || sLon == null || eLat == null || eLon == null || !valid(sLat, sLon) || !valid(eLat, eLon)) continue
            val share = f[12].takeIf { it.length > 10 } ?: continue
            return SharedTrip(NamedPt(f[2].ifBlank { "分享起点" }, sLat, sLon), NamedPt(f[5].ifBlank { "分享终点" }, eLat, eLon),
                mode = modeOf(s, f[7]), pathIdx = f[8].toIntOrNull()?.coerceAtLeast(0) ?: 0, shareParam = share, elebike = elebike(s))
        }
        return null
    }

    private fun fromSaddr(s: String): SharedTrip? {
        val sp = Regex("""shareParam=([^&"'\s,<>]+)""").find(s)?.groupValues?.get(1) ?: return null
        fun pt(key: String): NamedPt? {
            val v = Regex("""$key=([^&"'\s<>]+)""").find(s)?.groupValues?.get(1)?.let(::decodeAll) ?: return null
            val p = v.split(',')
            val lon = p.getOrNull(0)?.toDoubleOrNull() ?: return null
            val lat = p.getOrNull(1)?.toDoubleOrNull() ?: return null
            return if (valid(lat, lon)) NamedPt(p.drop(2).joinToString(",").ifBlank { if (key == "saddr") "分享起点" else "分享终点" }, lat, lon) else null
        }
        val a = pt("saddr") ?: return null
        val b = pt("daddr") ?: return null
        return SharedTrip(a, b, mode = modeOf(s, null), shareParam = decodeAll(sp), elebike = elebike(s))
    }

    private fun fromUri(s: String): SharedTrip? {
        val nested = Regex("""[?&]schema=([^&"'\s<>]+)""").find(s)?.groupValues?.get(1)?.let(::decodeAll)
        val u = nested ?: s
        if (!u.startsWith("amapuri://route") && !u.startsWith("androidamap://route")) return null
        val q = query(u)
        val gps = q["dev"]?.let { it != "0" } == true
        fun pt(lat: String?, lon: String?, name: String?, dflt: String): NamedPt? {
            val la = lat?.toDoubleOrNull() ?: return null
            val lo = lon?.toDoubleOrNull() ?: return null
            if (!valid(la, lo)) return null
            val (gla, glo) = if (gps) Gcj.fromWgs(la, lo) else la to lo
            return NamedPt(name?.ifBlank { null } ?: dflt, gla, glo)
        }
        val to = pt(q["dlat"], q["dlon"], q["dname"], "分享终点") ?: return null
        val from = pt(q["slat"], q["slon"], q["sname"], "分享起点")
        val lats = q["vialats"]?.split('|').orEmpty(); val lons = q["vialons"]?.split('|').orEmpty()
        val names = q["vianames"]?.split('|').orEmpty()
        val vias = lats.indices.mapNotNull { i -> pt(lats[i], lons.getOrNull(i), names.getOrNull(i), "途经点 ${i + 1}") }
        val mode = when (q["t"]) { "0" -> Mode.CAR; "3" -> Mode.BIKE; else -> null }
        return SharedTrip(from, to, vias, mode, elebike = q["rideType"] == "elebike")
    }

    private fun query(u: String): Map<String, String> =
        u.substringAfter('?', "").split('&').mapNotNull { kv ->
            val i = kv.indexOf('='); if (i <= 0) null else kv.substring(0, i) to decodeAll(kv.substring(i + 1))
        }.toMap()

    private fun valid(lat: Double, lon: Double) = lat in -90.0..90.0 && lon in -180.0..180.0 && !(lat == 0.0 && lon == 0.0)

    /** 解一层 %XX（UTF-8）；不认识的 % 原样留着；不把 + 当空格（名字里可能真有 +） */
    fun decode(s: String): String {
        if ('%' !in s) return s
        val out = java.io.ByteArrayOutputStream()
        var i = 0
        while (i < s.length) {
            val c = s[i]
            if (c == '%' && i + 2 < s.length && hex(s[i + 1]) >= 0 && hex(s[i + 2]) >= 0) {
                out.write(hex(s[i + 1]) * 16 + hex(s[i + 2])); i += 3
            } else {
                // 一段不含可解 % 的原文整段写（别把一对代理字符拆开）
                var j = i + 1
                while (j < s.length && s[j] != '%') j++
                out.write(s.substring(i, j).toByteArray(Charsets.UTF_8)); i = j
            }
        }
        return out.toString(Charsets.UTF_8.name())
    }

    fun decodeAll(s: String): String { var t = s; repeat(4) { val d = decode(t); if (d == t) return t; t = d }; return t }

    private fun hex(c: Char) = when (c) { in '0'..'9' -> c - '0'; in 'a'..'f' -> c - 'a' + 10; in 'A'..'F' -> c - 'A' + 10; else -> -1 }
}

/**
 * 跟着分享短链跳转，直到网址或网页里出现 [ShareLink.parse] 认得的路线信息（G16）。只读分享页本身（用户自己发出来的公开短链），
 * 不调高德接口、不用 Key。[fetch] 由 App 实现（不自动跟随跳转，返回 Location 头或网页正文），测试里用假的。
 */
class ShareResolver(private val fetch: (String) -> Page, private val maxHops: Int = 10) {
    data class Page(val location: String?, val body: String)

    /** 解析结果；[trip] 为 null 时 [why] 说原因，[names] 是分享文字里能看出的起终点名字（拿来填搜索框） */
    data class Result(val trip: SharedTrip?, val why: String?, val names: Pair<String?, String>?, val link: String?)

    fun resolve(text: String): Result {
        val names = ShareLink.namesFromText(text)
        ShareLink.parse(text)?.let { return Result(it, null, names, ShareLink.findLink(text)) }
        val link = ShareLink.findLink(text) ?: return Result(null, "分享内容里没有地图链接", names, null)
        var url = link
        val seen = HashSet<String>()
        try {
            repeat(maxHops) {
                if (!seen.add(url)) return Result(null, "分享链接跳转绕回来了", names, link)
                ShareLink.parse(url)?.let { return Result(it, null, names, link) }
                if (!url.startsWith("http")) return Result(null, "分享链接里没有起终点坐标", names, link)
                val p = fetch(url)
                if (p.location != null) { url = join(url, p.location); return@repeat }
                ShareLink.parse(p.body)?.let { return Result(it, null, names, link) }
                url = next(p.body)?.let { join(url, it) } ?: return Result(null, "分享页里没找到路线信息（可能不是路线分享，或已过期）", names, link)
            }
        } catch (e: Exception) {
            return Result(null, "打开分享链接失败：${e.message ?: e.javaClass.simpleName}", names, link)
        }
        return Result(null, "分享链接跳转太多次", names, link)
    }

    /** 网页里用脚本或 meta 跳转的下一个网址 */
    private fun next(body: String): String? =
        Regex("""(?:https?:)?//[A-Za-z0-9.\-]*amap\.com/[^"'\s<>\\]*(?:__r=|shareParam=|schema=)[^"'\s<>\\]*""").find(body)?.value
            ?: Regex("""location(?:\.href)?\s*=\s*["']([^"']+)["']""").find(body)?.groupValues?.get(1)
            ?: Regex("""http-equiv=["']refresh["'][^>]*url=([^"'>\s]+)""", RegexOption.IGNORE_CASE).find(body)?.groupValues?.get(1)

    private fun join(base: String, loc: String): String = when {
        loc.startsWith("//") -> "https:$loc"
        loc.contains("://") -> loc
        else -> runCatching { java.net.URI(base).resolve(loc).toString() }.getOrDefault(loc)
    }
}
