package io.github.pathgao.s3gate.nav

import android.os.Handler
import android.os.Looper
import com.amap.api.maps.model.LatLng
import com.amap.api.navi.AMapNavi
import com.amap.api.navi.enums.TravelStrategy
import com.amap.api.navi.model.AMapCarInfo
import com.amap.api.navi.model.NaviLatLng
import com.amap.api.navi.model.NaviPoi
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.nav.LatLon
import io.github.pathgao.s3gate.core.route.CalcFailure
import io.github.pathgao.s3gate.core.route.CalcRefused
import io.github.pathgao.s3gate.core.route.NamedPt
import io.github.pathgao.s3gate.core.route.RoutePlan

/**
 * 选路页（G7）和分享路线跟随（G16）的算路：高德导航 SDK 的算路接口（AMapNavi.calculateDriveRoute / calculateRideRoute），不用 Web 服务。
 * 摩托：驾车算路 + 车型 11 摩托车 + 「不走高速」开关；汽车：驾车算路 + 开关；自行车：骑行算路。都要多条时最多对比 3 条。
 * 结果借 [NavEngineAmap.calcHook] 截下来，不让导航引擎把它当成「开始导航」。坐标 GCJ-02。全部在主线程调（高德要求）。
 */
class RoutePlanner(private val engine: NavEngineAmap, ctx: android.content.Context) {
    private val navi = AMapNavi.getInstance(ctx.applicationContext)
    private val main = Handler(Looper.getMainLooper())

    companion object { const val REPLACED = "被新的算路取代" }

    data class Req(val mode: Mode, val from: NamedPt?, val to: NamedPt, val vias: List<NamedPt>, val strategy: RoutePlan.Strategy)

    /** [options] 最多 3 条；[paths] 每条的坐标（GCJ-02），算吻合度用 */
    data class Out(val options: List<RoutePlan.Option>, val paths: Map<Int, List<LatLon>>)

    private var pending: ((Result<Out>) -> Unit)? = null
    private val timeout = Runnable { finish(Result.failure(IllegalStateException("算路超时（30 秒没回音）"))) }

    /** 开始算；高德当场拒绝时直接回调失败 */
    fun calc(req: Req, done: (Result<Out>) -> Unit) {
        finish(Result.failure(IllegalStateException(REPLACED)))
        pending = done
        engine.calcHook = { ok, r ->
            if (ok) {
                val ids = r?.routeid?.toList().orEmpty()
                val all = navi.naviPaths.orEmpty()
                val picked = ids.mapNotNull { id -> all[id]?.let { id to it } }.ifEmpty {
                    if (all.isNotEmpty()) all.entries.map { it.key to it.value } else listOfNotNull(navi.naviPath?.let { -1 to it })
                }
                val opts = picked.map { (id, p) ->
                    RoutePlan.Option(id, p.allLength, p.allTime, p.trafficLightCount.takeIf { it > 0 } ?: p.lightList.orEmpty().size, p.tollCost)
                }
                val paths = picked.associate { (id, p) -> id to p.coordList.orEmpty().map { LatLon(it.latitude, it.longitude) } }
                finish(if (opts.isEmpty()) Result.failure(CalcFailure(null, "地图 SDK 没给出路线")) else Result.success(Out(RoutePlan.options(opts), paths)))
            } else finish(Result.failure(CalcFailure(r?.errorCode, r?.errorDetail)))
            true
        }
        main.postDelayed(timeout, 30_000)
        val ok = runCatching { start(req) }.getOrElse { finish(Result.failure(it)); return }
        if (!ok) finish(Result.failure(CalcRefused(if (req.mode == Mode.BIKE && req.from == null && req.vias.isNotEmpty())
            "骑行带途经点要先有定位" else "地图 SDK 拒绝算路（多半是没定位或 Key 不对）")))
    }

    fun cancel() = finish(null)

    private fun finish(r: Result<Out>?) {
        val p = pending ?: return
        pending = null
        engine.calcHook = null
        main.removeCallbacks(timeout)
        r?.let(p)
    }

    private fun poi(p: NamedPt) = NaviPoi(p.name, LatLng(p.lat, p.lon), null)

    private fun start(r: Req): Boolean {
        val to = poi(r.to)
        val vias = r.vias.map(::poi)
        val from = r.from?.let(::poi)
        return when (r.mode) {
            Mode.BIKE -> when {
                from != null -> navi.calculateRideRoute(from, vias, to, if (r.strategy.multiple) TravelStrategy.MULTIPLE else TravelStrategy.SINGLE)
                vias.isEmpty() -> navi.calculateRideRoute(NaviLatLng(r.to.lat, r.to.lon))
                else -> false
            }
            else -> {
                navi.setCarInfo(AMapCarInfo().apply {
                    if (r.mode == Mode.MOTO) { carType = "11"; motorcycleCC = 250 } else carType = "0"
                })
                val s = r.strategy
                navi.calculateDriveRoute(from, to, vias, navi.strategyConvert(s.avoidJam, s.noHighway, s.avoidToll, s.preferHighway, s.multiple))
            }
        }
    }
}
