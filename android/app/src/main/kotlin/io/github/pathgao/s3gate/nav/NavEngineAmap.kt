package io.github.pathgao.s3gate.nav

import android.content.Context
import com.amap.api.maps.model.LatLng
import com.amap.api.navi.AMapNavi
import android.util.Log
import com.amap.api.navi.AimlessModeListener
import com.amap.api.navi.SimpleNaviListener
import com.amap.api.navi.enums.AimLessMode
import com.amap.api.navi.model.AMapNaviTrafficFacilityInfo
import com.amap.api.navi.model.AimLessModeCongestionInfo
import com.amap.api.navi.model.AimLessModeStat
import io.github.pathgao.s3gate.core.nav.Facility
import com.amap.api.navi.enums.NaviType
import com.amap.api.navi.enums.TravelStrategy
import com.amap.api.navi.model.AMapCalcRouteResult
import com.amap.api.navi.model.AMapCarInfo
import com.amap.api.navi.model.AMapLaneInfo
import com.amap.api.navi.model.AMapNaviCameraInfo
import com.amap.api.navi.model.AMapNaviLocation
import com.amap.api.navi.model.NaviInfo
import com.amap.api.navi.model.NaviLatLng
import com.amap.api.navi.model.NaviPoi
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.gate.proto.MotoNav
import io.github.pathgao.s3gate.core.geo.Gcj
import io.github.pathgao.s3gate.core.nav.LatLon
import io.github.pathgao.s3gate.core.nav.NavEvent
import io.github.pathgao.s3gate.core.route.CalcFailure
import io.github.pathgao.s3gate.core.route.CalcRefused
import io.github.pathgao.s3gate.gate.GateHub

/**
 * 高德导航（AMapNavi，11.3.100）→ [NavEvent]。接口名都在 jar 里 javap 核对过（B5.md）。
 * 自行车模式骑行算路；摩托模式驾车算路 + 车型「11 摩托车」；汽车模式驾车算路。高德的坐标是 GCJ-02，进 [NavEvent] 前转 WGS-84。
 * 语音由 [NavVoice] 按设置开高德自带或系统语音（G4）。所有调用在主线程（高德要求）
 */
class NavEngineAmap(ctx: Context, private val sink: NavSink) : NavEngine {
    private val navi: AMapNavi = AMapNavi.getInstance(ctx.applicationContext)
    private var simulate = false
    private var calculating = false
    private var started = false

    private val l = object : SimpleNaviListener() {
        override fun onCalculateRouteSuccess(r: AMapCalcRouteResult?) {
            if (calcHook?.invoke(true, r) == true) return
            calculating = false
            val now = GateHub.now()
            route(now)?.let(sink::event)
            if (!started) {
                started = true
                if (simulate) navi.setEmulatorNaviSpeed(EMU_KMH)
                if (!navi.startNavi(if (simulate) NaviType.EMULATOR else NaviType.GPS)) sink.failed(IllegalStateException("导航没能开始（startNavi 返回 false）"))
                else sink.status(null)
            } else sink.event(NavEvent.Rerouting(now, false))
        }

        override fun onCalculateRouteFailure(r: AMapCalcRouteResult?) {
            if (calcHook?.invoke(false, r) == true) return
            calculating = false
            // 导航中重算失败：沿用原路线，只说一句；开导航时失败：卡片换成失败态（V5）
            if (started) { sink.status("重新算路没成功，先按原路线走"); sink.event(NavEvent.Rerouting(GateHub.now(), false)) }
            else sink.failed(CalcFailure(r?.errorCode, r?.errorDetail))
        }

        override fun onNaviInfoUpdate(i: NaviInfo?) {
            i ?: return
            sink.event(NavEvent.Info(GateHub.now(), i.iconType, i.curStepRetainDistance, i.pathRetainDistance, i.pathRetainTime,
                i.routeRemainLightCount, i.nextRoadName, i.currentRoadName))
        }

        override fun onLocationChange(loc: AMapNaviLocation?) {
            val c = loc?.coord ?: return
            // AMapNaviLocation.getSpeed 是 km/h（高德文档；要真机验）
            sink.event(NavEvent.Loc(GateHub.now(), wgs(c.latitude, c.longitude), loc.speed / 3.6f, loc.bearing))
        }

        override fun showLaneInfo(info: AMapLaneInfo?) {
            info ?: return
            val n = info.laneCount.coerceIn(0, 8)
            sink.event(NavEvent.Lanes(GateHub.now(), info.backgroundLane.take(n), info.frontLane.take(n)))
        }

        override fun hideLaneInfo() { sink.event(NavEvent.Lanes(GateHub.now(), emptyList(), emptyList())) }

        override fun updateCameraInfo(cams: Array<out AMapNaviCameraInfo>?) {
            // 电子眼的 getX/getY 是经度、纬度（GCJ-02）
            sink.event(NavEvent.Cameras(GateHub.now(), cams.orEmpty().map {
                NavEvent.Cam(wgs(it.y, it.x), camIcon(it.cameraType), it.cameraSpeed, it.cameraDistance)
            }))
        }

        override fun onReCalculateRouteForYaw() { sink.event(NavEvent.Rerouting(GateHub.now(), true)); yawHook?.invoke() }
        override fun onReCalculateRouteForTrafficJam() { sink.event(NavEvent.Rerouting(GateHub.now(), true)) }
        override fun onTrafficStatusUpdate() { sink.event(NavEvent.Traffic(GateHub.now(), jams())) }
        override fun onGpsSignalWeak(weak: Boolean) { sink.event(NavEvent.GpsWeak(GateHub.now(), weak)) }
        override fun onArrivedWayPoint(i: Int) { sink.event(NavEvent.Waypoint(GateHub.now())) }
        override fun onArriveDestination() { sink.event(NavEvent.Arrived(GateHub.now())) }
        // G1 道路安全提示：数组是整张表，单个是更新（导航和巡航都会回调）
        override fun OnUpdateTrafficFacility(a: Array<out AMapNaviTrafficFacilityInfo>?) { sink.event(NavEvent.Facilities(GateHub.now(), facilities(a.orEmpty().toList()), true)) }
        override fun OnUpdateTrafficFacility(f: AMapNaviTrafficFacilityInfo?) { f ?: return; sink.event(NavEvent.Facilities(GateHub.now(), facilities(listOf(f)), false)) }
        // G3 更快路线：(新路线编号, 旧路线编号, 省的秒数, 说明)
        override fun onSuggestChangePath(newId: Long, oldId: Long, saveSec: Int, text: String?) {
            suggestId = newId
            Log.i(TAG, "高德建议换路：新 $newId 旧 $oldId 省 $saveSec 秒 ${text ?: ""}")
            sink.event(NavEvent.Faster(GateHub.now(), maxOf(1, (saveSec + 30) / 60)))
        }
        // 换了路线（接受更快路线、高德自己切主路线）：把新路线发出去
        override fun onUpdateNaviPath() { if (started) route(GateHub.now())?.let(sink::event) }
        // G4 系统语音：高德把要念的话给我们
        override fun onGetNavigationText(text: String?) { NavVoice.onText(text) }
        override fun onGetNavigationText(type: Int, text: String?) { NavVoice.onText(text) }

        override fun onEndEmulatorNavi() { sink.event(NavEvent.Arrived(GateHub.now())) }
    }

    init {
        NavVoice.attach(navi)
        navi.addAMapNaviListener(l)
    }

    override fun start(dest: Place, mode: Mode, simulate: Boolean, from: LatLon?, noHighway: Boolean) {
        this.simulate = simulate
        started = false
        calculating = true
        sink.status("算路中…")
        val to = NaviPoi(dest.name, LatLng(dest.gcj.lat, dest.gcj.lon), null)
        val start = from?.let { NaviPoi("起点", LatLng(it.lat, it.lon), null) }
        val ok = when (mode) {
            Mode.BIKE -> if (start != null) navi.calculateRideRoute(start, to, TravelStrategy.SINGLE)
                         else navi.calculateRideRoute(NaviLatLng(dest.gcj.lat, dest.gcj.lon))
            else -> {
                navi.setCarInfo(AMapCarInfo().apply {
                    if (mode == Mode.MOTO) { carType = "11"; motorcycleCC = 250 } else carType = "0"
                })
                // 躲拥堵；不走高速只在失败后「改用汽车、不走高速再算」时开；只要一条
                navi.calculateDriveRoute(start, to, emptyList(), navi.strategyConvert(true, noHighway, false, false, false))
            }
        }
        if (!ok) { calculating = false; sink.failed(CalcRefused("地图 SDK 拒绝算路（多半是没定位或 Key 不对）")) }
    }

    /** 选路页（G7）、分享路线跟随（G16）自己发起的算路：结果先给它，返回 true 就不按导航的算路处理 */
    var calcHook: ((ok: Boolean, r: AMapCalcRouteResult?) -> Boolean)? = null
    /** 高德判定偏航、开始自己重算时（G16 分享路线跟随用） */
    var yawHook: (() -> Unit)? = null

    /** 选路页算好、用户选中的那条（[routeId]）开始导航；已经在导航时换成它（G16 偏航后按原路线重算） */
    fun startPlanned(routeId: Int, simulate: Boolean) {
        calculating = false
        if (routeId >= 0) navi.selectRouteId(routeId)
        val now = GateHub.now()
        route(now)?.let(sink::event)
        val type = if (started) (if (this.simulate) NaviType.EMULATOR else NaviType.GPS) else if (simulate) NaviType.EMULATOR else NaviType.GPS
        if (started) { navi.startNavi(type); sink.event(NavEvent.Rerouting(now, false)); return }
        this.simulate = simulate
        started = true
        if (simulate) navi.setEmulatorNaviSpeed(EMU_KMH)
        if (!navi.startNavi(type)) sink.failed(IllegalStateException("导航没能开始（startNavi 返回 false）")) else sink.status(null)
    }

    override fun stop() {
        NavVoice.stopSpeaking()
        suggestId = null
        if (started || calculating) navi.stopNavi()
        started = false; calculating = false
        sink.event(NavEvent.Ended(GateHub.now()))
    }

    override fun close() {
        stopCruise()
        NavVoice.detach()
        navi.removeAMapNaviListener(l)
        AMapNavi.destroy()
    }

    // ---------------- G3 更快路线 ----------------
    private var suggestId: Long? = null

    /** 用户点「换这条」：切到高德建议的那条（selectMainPathID），新路线由 onUpdateNaviPath 发出去 */
    override fun acceptFaster(): Boolean {
        val id = suggestId ?: return false
        suggestId = null
        val ok = runCatching { navi.selectMainPathID(id) }.isSuccess
        sink.event(NavEvent.Faster(GateHub.now(), 0))
        sink.status(if (ok) "已换到更快的路线" else "没能换路线，继续按原路线走")
        return ok
    }

    // ---------------- G12 模拟导航暂停、调速 ----------------
    override fun pause(on: Boolean) {
        if (!started || !simulate) return
        if (on) navi.pauseNavi() else navi.resumeNavi()
    }

    override fun simSpeed(kmh: Int) {
        if (simulate) navi.setEmulatorNaviSpeed(kmh)
    }

    // ---------------- G6 巡航 ----------------
    private var cruising = false

    private val aimless = object : AimlessModeListener {
        override fun onUpdateTrafficFacility(a: Array<out AMapNaviTrafficFacilityInfo>?) {
            sink.event(NavEvent.Facilities(GateHub.now(), facilities(a.orEmpty().toList()), true))
        }
        // 巡航的电子眼：类型号和导航的 CameraType 不是一套，图标只分测速（有限速）和监控
        override fun onUpdateAimlessModeElecCameraInfo(a: Array<out AMapNaviTrafficFacilityInfo>?) {
            sink.event(NavEvent.Cameras(GateHub.now(), a.orEmpty().mapNotNull { f ->
                val (lat, lon) = facPos(f) ?: return@mapNotNull null
                NavEvent.Cam(wgs(lat, lon), if (f.limitSpeed > 0) 2 else 1, f.limitSpeed, f.distance)
            }))
        }
        override fun updateAimlessModeStatistics(s: AimLessModeStat?) {}
        override fun updateAimlessModeCongestionInfo(c: AimLessModeCongestionInfo?) {}
    }

    /** 不设目的地，只要电子眼和道路安全提示（AimLessMode 3） */
    override fun startCruise(): Boolean {
        if (cruising) return true
        if (started || calculating) { navi.stopNavi(); started = false; calculating = false }
        navi.addAimlessModeListener(aimless)
        val ok = runCatching { navi.startAimlessMode(AimLessMode.CAMERA_AND_SPECIALROAD_DETECTED) }.isSuccess
        if (!ok) { navi.removeAimlessModeListener(aimless); return false }
        cruising = true
        return true
    }

    override fun stopCruise() {
        if (!cruising) return
        cruising = false
        runCatching { navi.stopAimlessMode() }
        navi.removeAimlessModeListener(aimless)
    }

    private val seenFac = mutableSetOf<Int>()

    /** 安全提示 → [NavEvent.Cam]（图标 16–25）。电子眼类的跳过；新见到的原始类型写一行日志，实测后补 [Facility] 表 */
    private fun facilities(a: List<AMapNaviTrafficFacilityInfo>): List<NavEvent.Cam> = a.mapNotNull { f ->
        val type = f.broadcastType
        if (seenFac.add(type)) Log.i(TAG_FAC, "安全提示类型 $type → 图标 ${Facility.icon(type)}（${Facility.name(Facility.icon(type))}），限速 ${f.limitSpeed}，${f.distance} 米")
        if (Facility.isCamera(type)) return@mapNotNull null
        val (lat, lon) = facPos(f) ?: return@mapNotNull null
        NavEvent.Cam(wgs(lat, lon), Facility.icon(type), 0, f.distance)
    }

    /** 设施的经纬度（GCJ-02）：字段和 getCoorX/Y 两套，哪套有值用哪套 */
    private fun facPos(f: AMapNaviTrafficFacilityInfo): Pair<Double, Double>? {
        val lat = f.latitude.takeIf { it != 0.0 } ?: f.coorY
        val lon = f.longitude.takeIf { it != 0.0 } ?: f.coorX
        return if (lat == 0.0 || lon == 0.0) null else lat to lon
    }

    private fun route(t: Long): NavEvent.Route? {
        val p = navi.naviPath ?: return null
        val pts = p.coordList.orEmpty().map { wgs(it.latitude, it.longitude) }
        val lights = p.lightList.orEmpty().map { wgs(it.latitude, it.longitude) }
        return NavEvent.Route(t, pts, p.allLength, lights, jams())
    }

    /** 路况：高德按路线顺序给每段长度和状态（0 未知 1 畅通 2 缓行 3 拥堵 4 严重拥堵），换成离起点的米数 */
    private fun jams(): List<MotoNav.Jam> {
        val ts = navi.naviPath?.trafficStatuses ?: return emptyList()
        var at = 0
        val out = mutableListOf<MotoNav.Jam>()
        for (s in ts) {
            val len = s.length
            if (s.status >= 2) out += MotoNav.Jam(at, at + len, s.status.coerceAtMost(4))
            at += len
        }
        return out
    }

    companion object {
        /** 高德模拟导航车速 km/h */
        const val EMU_KMH = 40
        private const val TAG = "S3GateNav"
        private const val TAG_FAC = "S3GateFac"

        fun wgs(lat: Double, lon: Double): LatLon = Gcj.toWgs(lat, lon).let { LatLon(it.first, it.second) }

        /** 高德 CameraType → 协议 `#c` 图标（协议第 2.3 节图标表） */
        fun camIcon(type: Int): Int = when (type) {
            0 -> 2; 1 -> 1; 2 -> 3; 3 -> 4; 4 -> 5; 5 -> 6; 6 -> 7; 8 -> 8; 9 -> 9; 10 -> 10; 11 -> 11
            else -> 0
        }
    }
}
