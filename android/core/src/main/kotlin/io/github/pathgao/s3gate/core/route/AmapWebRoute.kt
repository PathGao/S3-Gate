package io.github.pathgao.s3gate.core.route

import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.nav.LatLon
import io.github.pathgao.s3gate.core.phone.Json

/**
 * 用高德手机网页自己用的内部接口还原分享的原路线（G16，用户 2026-12-08 批准）。不用任何 Key，只带分享里本来就有的
 * 起终点和 shareParam。这里只管「拼网址」和「解析返回」，联网在 App（AmapWebRouteSource）。
 *
 * 三种返回（字段名按高德网页接口，坐标 GCJ-02）：
 * - 驾车 `driving.json`：`path_list[第几条]`，里面 `path[]` 是一条条路（`name`、`length`、`segments[].coor` = [[经,纬],…]），
 *   整条线也可能单独在 `oneRoute`（[[经,纬],…]）；`distance`、`drivetime`、`traffic_lights`
 * - 摩托 `motor`：`data.paths[第几条]`，`coords` = [{lat,lon},…]；`segments[].links[]` 记在 coords 里的起止下标；
 *   `group[]` 是一条条路（`name`、`start_id` 第一个 segment、`count` 几个 segment）；`distance`、`travel_time`、`traffic_light_count`
 * - 骑行 `ride.json`：`data.paths[第几条].steps[]`（`road`、`polyline` = "经,纬;经,纬"）；`distance`、`duration`
 * 顶层 `code` 为 1 表示成功。
 */
object AmapWebRoute {
    const val HOST = "m.amap.com"
    const val VERIFY = "地图要求人机验证，已按起终点重新规划"

    /** 高德要人机验证：直接放弃，不绕 */
    class NeedVerify : Exception(VERIFY)

    /** 这次分享该请求哪个网址；没有 shareParam、电动车返回 null */
    fun url(t: SharedTrip, uuid: String): String? {
        val sp = t.shareParam?.takeIf { it.isNotBlank() } ?: return null
        if (t.elebike) return null
        val enc = { s: String -> java.net.URLEncoder.encode(s, "UTF-8") }
        val o = t.from?.let { "${it.lon},${it.lat}" }
        val d = "${t.to.lon},${t.to.lat}"
        return when (t.mode ?: Mode.CAR) {
            Mode.MOTO -> "https://$HOST/service/navigation/motor?shareParam=${enc(sp)}&uuid=$uuid"
            Mode.BIKE -> o?.let { "https://$HOST/service/navigation/ride.json?origin=$it&destination=$d&rideType=bike&shareParam=${enc(sp)}&uuid=$uuid" }
            Mode.CAR -> o?.let { "https://$HOST/service/navigation/driving.json?origin=$it&destination=$d&strategy=10&shareParam=${enc(sp)}&uuid=$uuid" }
        }
    }

    /** 网页正文像不像人机验证页 */
    fun isVerifyPage(body: String): Boolean {
        val b = body.lowercase()
        return listOf("punish-component", "awsc", "nocaptcha", "captcha", "slide-verify", "x5secdata").any { it in b }
    }

    /** 解析返回。失败的 message 直接给界面（带「已按起终点重新规划」） */
    fun parse(mode: Mode?, body: String, pathIdx: Int): Result<OriginalRoute> = runCatching {
        val t = body.trimStart()
        if (!t.startsWith("{")) throw if (isVerifyPage(t)) NeedVerify() else fail("返回的不是路线数据")
        val root = Json.obj(runCatching { Json.parse(t) }.getOrElse { throw fail("返回的数据解析不了") })
        val code = root["code"]?.toString()?.removeSuffix(".0")
        if (code != "1") {
            val why = listOf("message", "msg", "info").firstNotNullOfOrNull { Json.str(root, it)?.takeIf { s -> s.isNotBlank() && s != "null" } }
            throw if (why != null && isVerifyPage(why)) NeedVerify() else fail("没有还原这条路线（code ${code ?: "空"}${why?.let { "，${it.take(60)}" } ?: ""}）")
        }
        val r = when (mode ?: Mode.CAR) {
            Mode.CAR -> car(root, pathIdx)
            Mode.MOTO -> motor(root, pathIdx)
            Mode.BIKE -> ride(root, pathIdx)
        }
        if (r.pts.size < 2) throw fail("返回的路线没有坐标")
        r
    }

    private fun fail(why: String) = IllegalStateException("$why，已按起终点重新规划")

    private fun pick(list: List<Any?>, i: Int): Map<String, Any?> {
        if (list.isEmpty()) throw fail("返回的数据里没有路线")
        return Json.obj(list[if (i in list.indices) i else 0])
    }

    private fun ok(lat: Double?, lon: Double?) = lat != null && lon != null && lat in -90.0..90.0 && lon in -180.0..180.0

    /** 一段段点接成整条线，记下每段在整条线里的下标；和上一点重合的不重复放 */
    private class Builder {
        val pts = ArrayList<LatLon>()
        val roads = ArrayList<OriginalRoute.Road>()
        fun add(p: LatLon) { val q = pts.lastOrNull(); if (q == null || q.lat != p.lat || q.lon != p.lon) pts += p }
        fun road(name: String, seg: List<LatLon>) {
            if (seg.isEmpty()) return
            val first = (pts.size - 1).coerceAtLeast(0).let { if (pts.isNotEmpty() && pts.last() == seg.first()) it else pts.size }
            seg.forEach(::add)
            if (pts.size - 1 > first) roads += OriginalRoute.Road(name, first, pts.size - 1)
        }
    }

    private fun lonLatPairs(v: Any?): List<LatLon> = Json.arr(v).mapNotNull { e ->
        val a = Json.arr(e)
        val lon = (a.getOrNull(0) as? Double) ?: a.getOrNull(0)?.toString()?.toDoubleOrNull()
        val lat = (a.getOrNull(1) as? Double) ?: a.getOrNull(1)?.toString()?.toDoubleOrNull()
        if (ok(lat, lon)) LatLon(lat!!, lon!!) else null
    }

    private fun car(root: Map<String, Any?>, idx: Int): OriginalRoute {
        val p = pick(Json.arr(root["path_list"]), idx)
        val b = Builder()
        for (road in Json.arr(p["path"]).map(Json::obj)) {
            val seg = Json.arr(road["segments"]).flatMap { lonLatPairs(Json.obj(it)["coor"]) }
            b.road(Json.str(road, "name").orEmpty(), seg)
        }
        // 有整条线就用它当点列（更全），分路信息按最近点对回去不值当：没有分路时只用整条线
        val whole = lonLatPairs(p["oneRoute"])
        val out = if (b.pts.size < 2 && whole.size >= 2) Builder().apply { whole.forEach(::add) } else b
        return OriginalRoute(out.pts, out.roads, Json.int(p, "distance") ?: 0, Json.int(p, "drivetime") ?: 0,
            Json.int(p, "traffic_lights") ?: Json.int(p, "trafficlights") ?: 0)
    }

    private fun motor(root: Map<String, Any?>, idx: Int): OriginalRoute {
        val p = pick(Json.arr(Json.obj(root["data"])["paths"]), idx)
        val raw = Json.arr(p["coords"]).map(Json::obj).map { Json.dbl(it, "lat") to Json.dbl(it, "lon") }
        if (raw.any { !ok(it.first, it.second) }) throw fail("返回的摩托路线坐标不对")
        val all = raw.map { LatLon(it.first!!, it.second!!) }
        val segs = Json.arr(p["segments"]).map(Json::obj)
        fun span(si: Int): Pair<Int, Int>? {
            val links = Json.arr(segs.getOrNull(si)?.get("links")).map(Json::obj)
            val a = links.firstOrNull()?.let { Json.int(it, "begin_index") } ?: return null
            val z = links.lastOrNull()?.let { Json.int(it, "end_index") } ?: return null
            return if (a in all.indices && z in a until all.size) a to z else null
        }
        val b = Builder()
        val groups = Json.arr(p["group"]).map(Json::obj)
        var used = -1
        for (g in groups) {
            val s0 = Json.int(g, "start_id") ?: continue
            val n = (Json.int(g, "count") ?: 1).coerceAtLeast(1)
            val a = span(s0) ?: continue
            val z = span(s0 + n - 1) ?: a
            if (a.first < used) continue   // 乱序的不要
            b.road(Json.str(g, "name").orEmpty(), all.subList(a.first, z.second + 1))
            used = z.second
        }
        // 分路不全：整条线按坐标放，不要分路
        val out = if (b.pts.size < all.size / 2) Builder().apply { all.forEach(::add) } else b
        return OriginalRoute(out.pts, out.roads, Json.int(p, "distance") ?: 0, Json.int(p, "travel_time") ?: 0, Json.int(p, "traffic_light_count") ?: 0)
    }

    private fun ride(root: Map<String, Any?>, idx: Int): OriginalRoute {
        val p = pick(Json.arr(Json.obj(root["data"])["paths"]), idx)
        val b = Builder()
        for (st in Json.arr(p["steps"]).map(Json::obj)) {
            val seg = Json.str(st, "polyline").orEmpty().split(';').mapNotNull { s ->
                val f = s.split(','); val lon = f.getOrNull(0)?.trim()?.toDoubleOrNull(); val lat = f.getOrNull(1)?.trim()?.toDoubleOrNull()
                if (ok(lat, lon)) LatLon(lat!!, lon!!) else null
            }
            b.road(Json.str(st, "road").orEmpty(), seg)
        }
        return OriginalRoute(b.pts, b.roads, Json.int(p, "distance") ?: 0, Json.int(p, "duration") ?: 0, 0)
    }
}
