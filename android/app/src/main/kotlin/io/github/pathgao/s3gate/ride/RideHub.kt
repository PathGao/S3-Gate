package io.github.pathgao.s3gate.ride

import android.annotation.SuppressLint
import android.content.Context
import io.github.pathgao.s3gate.BuildConfig
import io.github.pathgao.s3gate.core.climb.ClimbPhase
import io.github.pathgao.s3gate.core.climb.ClimbSnap
import io.github.pathgao.s3gate.core.feed.Fix
import io.github.pathgao.s3gate.core.feed.PhoneFeed
import io.github.pathgao.s3gate.core.gate.proto.BindState
import io.github.pathgao.s3gate.core.gate.proto.GateIn
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.gate.proto.Sub
import io.github.pathgao.s3gate.core.record.EventRow
import io.github.pathgao.s3gate.core.record.GRow
import io.github.pathgao.s3gate.core.record.ModelRow
import io.github.pathgao.s3gate.core.record.PhoneRide
import io.github.pathgao.s3gate.core.record.RecordStore
import io.github.pathgao.s3gate.core.record.RideRecorder
import io.github.pathgao.s3gate.core.record.Summary
import io.github.pathgao.s3gate.core.record.TrackMerger
import io.github.pathgao.s3gate.core.record.TrackRow
import io.github.pathgao.s3gate.core.state.Step
import io.github.pathgao.s3gate.gate.GateHub
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.TimeZone

/** 界面看的记录和实时数据 */
data class RideUi(
    val ride: PhoneRide = PhoneRide(),
    /** 正在记的这次 */
    val recordId: String? = null,
    val mode: Mode? = null,
    /** 记录中：已记的秒数（不含暂停）、距离、累计爬升 */
    val timerS: Int = 0,
    val distM: Double = 0.0,
    /** 这一秒合并后的数据（不记录时也算，首页显示用） */
    val now: TrackRow? = null,
    /** 坡度质量：0 没有 1 粗略 2 好 */
    val gradeQ: Int = 0,
    /** 手机定位、气压计在不在推 */
    val feedsOn: Boolean = false,
    val hasBaro: Boolean = false,
    /** 刚保存完的摘要（SAVED 时） */
    val saved: Summary? = null,
    /** 爬坡识别（自行车）：在坡上或刚登顶时有 */
    val climb: ClimbSnap? = null,
    /** 仪表骑行模型（G,LM），3 秒内的 */
    val model: GateIn.LiveModel? = null,
)

/**
 * 记录底座（设计文档 2.5、4.2 的 PhoneFeeds + Recorder）：手机定位 → 推给仪表（#v #p #SG #CG）、合并仪表 G,LR 写 track.csv。
 * 全部状态只在 [GateHub.dispatcher] 里读写（和仪表会话同一个线程），界面只读 [ui] 和 [records]。
 */
@SuppressLint("StaticFieldLeak")  // 只存 applicationContext
object RideHub {
    private lateinit var ctx: Context
    private val scope by lazy { CoroutineScope(SupervisorJob() + GateHub.dispatcher) }
    private lateinit var store: RecordStore
    private val feed = PhoneFeed()
    private val merger = TrackMerger()
    private var shown = TrackMerger()
    private var ride = PhoneRide()
    private var rec: RideRecorder? = null
    private var recMode: Mode? = null
    private var saved: Summary? = null
    private var linkUp = false
    private var wasConnected = false
    private var foreground = false
    private var lastFixAt: Long? = null
    private var gaugeOffset: Long? = null
    private val lostSensors = mutableSetOf<String>()
    private var feeds: PhoneFeeds? = null
    private var modelWrittenAt = 0L
    private const val MODEL_FRESH_MS = 3_000L

    private val _ui = MutableStateFlow(RideUi())
    val ui: StateFlow<RideUi> = _ui.asStateFlow()
    private val _records = MutableStateFlow<List<Summary>>(emptyList())
    val records: StateFlow<List<Summary>> = _records.asStateFlow()

    fun init(c: Context) {
        if (::ctx.isInitialized) return
        ctx = c.applicationContext
        store = RecordStore(File(ctx.filesDir, "records").also { it.mkdirs() })
        feeds = PhoneFeeds(ctx)
        scope.launch {
            val back = store.recover()
            if (back.isNotEmpty()) GateHub.say("上次记录没正常结束，已补存 ${back.size} 条")
            _records.value = store.list()
            while (isActive) { tick(GateHub.now()); delay(1_000) }
        }
    }

    fun store() = store

    // ---------- 界面调用 ----------

    /** 开始记录（S12）。[waitFix] = 等到定位再开始；没有定位权限时界面先拦 */
    fun start(waitFix: Boolean = true) = act(if (waitFix) PhoneRide.Event.Start else PhoneRide.Event.StartWithoutFix)
    fun pause() = act(PhoneRide.Event.Pause)
    fun resume() = act(PhoneRide.Event.Resume)
    fun stop() = act(PhoneRide.Event.Stop)
    fun done() = act(PhoneRide.Event.Done)
    fun retrySave() = act(PhoneRide.Event.RetrySave)

    /** 打一个标记（FIT 里是一圈） */
    fun mark() = scope.launch { rec?.event(EventRow(GateHub.now(), "lap")); GateHub.say("已打标记") }

    fun delete(id: String) = scope.launch { store.delete(id); _records.value = store.list() }

    /** debug 启动参数用：最新一条记录的三种导出写到 cache/exports（验收脚本用 run-as 取出来） */
    fun exportLatest() = scope.launch {
        val s = store.list().firstOrNull() ?: run { GateHub.say("没有记录可导出"); return@launch }
        val files = ExportKind.entries.filter { it.allowed(s.mode) }.map { Exporter.build(ctx, s, it).name }
        GateHub.say("已导出 ${files.joinToString("、")}")
    }

    /** App 到前台 / 退后台：前台或记录中订阅 G,LR（设计文档 6.3） */
    fun setForeground(on: Boolean) = scope.launch { foreground = on; resubscribe(); refeeds() }

    /** 定位权限刚给了 */
    fun permissionsChanged() = scope.launch { refeeds() }

    // ---------- 传输层、手机传感器调用（都在 dispatcher 里） ----------

    internal fun onLink(up: Boolean) { linkUp = up; refeeds() }

    internal fun onFix(f: Fix) {
        lastFixAt = f.tMs
        val mode = GateHub.current.mode
        val msgs = feed.onFix(f, mode)
        // 模拟导航时车速、位置由导航发，手机 GPS 的不发（B5）
        GateHub.feed(if (io.github.pathgao.s3gate.phone.PhoneHub.simulating) msgs.filterNot { it.startsWith("#v,") || it.startsWith("#p,") } else msgs)
        io.github.pathgao.s3gate.phone.PhoneHub.onPos(io.github.pathgao.s3gate.core.nav.LatLon(f.lat, f.lon), f.tMs)
    }

    /** `#p` 用的坐标系（还没定位过是 null）。导航的电子眼、路线、底图都用同一个（B5） */
    internal val posFrame get() = feed.posFrame

    internal fun onPressure(tMs: Long, hPa: Double) { feed.onPressure(tMs, hPa) }

    internal fun onGate(m: GateIn, now: Long) {
        when (m) {
            is GateIn.Wheel -> feed.onWheel(now, m.meters)
            is GateIn.LiveG -> {
                val off = (now - m.tMs).let { o -> gaugeOffset?.let { minOf(it, o) } ?: o }
                gaugeOffset = off
                if (recording()) rec?.g(GRow(m.tMs + off, m.leanX10?.div(10.0), m.latX100?.div(100.0), m.lonX100?.div(100.0)))
            }
            is GateIn.Bind -> if (ride.active) {
                val name = m.kind.label
                when {
                    m.state == BindState.LOST && lostSensors.add(name) -> { step(PhoneRide.Event.SensorLost(name)); rec?.event(EventRow(now, "sensor_lost", m.kind.code)) }
                    m.state == BindState.CONNECTED && lostSensors.remove(name) -> { step(PhoneRide.Event.SensorBack(name)); rec?.event(EventRow(now, "sensor_back", m.kind.code)) }
                }
            }
            is GateIn.ModeIs -> { rememberMode(m.mode); resubscribe() }
            is GateIn.Hello -> { rememberMode(m.mode); resubscribe() }
            else -> {}
        }
    }

    // ---------- 内部 ----------

    private fun act(e: PhoneRide.Event) = scope.launch {
        val before = ride.state
        if (!step(e)) return@launch
        val now = GateHub.now()
        when (e) {
            PhoneRide.Event.Start, PhoneRide.Event.StartWithoutFix -> { RideService.start(ctx); lostSensors.clear(); if (ride.state == PhoneRide.State.RECORDING) open(now) }
            PhoneRide.Event.Pause -> rec?.event(EventRow(now, "pause"))
            PhoneRide.Event.Resume -> rec?.event(EventRow(now, "resume"))
            PhoneRide.Event.Stop -> if (before == PhoneRide.State.ACQUIRING) RideService.stop(ctx) else save(now)
            PhoneRide.Event.RetrySave -> save(now)
            PhoneRide.Event.Done -> { saved = null }
            else -> {}
        }
        resubscribe(); refeeds(); publish(now)
    }

    /** 状态机走一步；拒绝时说原因 */
    private fun step(e: PhoneRide.Event): Boolean = when (val r = ride.on(e)) {
        is Step.Ok -> { ride = r.next; true }
        is Step.Rejected -> { GateHub.say(r.why); false }
    }

    private fun open(now: Long) {
        val mode = GateHub.current.mode ?: lastMode()
        val utc = System.currentTimeMillis()
        val id = SimpleDateFormat("yyyyMMdd-HHmmss", Locale.ROOT).format(Date(utc))
        val g = GateHub.current
        val extra = linkedMapOf<String, Any?>("app" to BuildConfig.VERSION_NAME, "fw" to g.hello?.firmware, "gate" to g.deviceName)
        listOf("ftp", "hrm", "kg", "bkg", "whl", "cp", "wp", "fit", "base", "cda", "crr").forEach { k -> g.settings[k]?.toIntOrNull()?.let { extra[k] = it } }
        g.settings["dt"]?.takeIf { it.isNotEmpty() }?.let { extra["dt"] = it }
        rec = store.start(id, mode, utc, now, TimeZone.getDefault().getOffset(utc) / 1000, extra).also { it.event(EventRow(now, "start")) }
        recMode = mode
        // 仪表行程计数器清零，两边的里程、时长对齐；累计爬升同时清零（设计文档 2.5、6.3 #SR）
        if (GateHub.resetTrip()) rec?.event(EventRow(now, "reset_trip"))
        feed.resetAscent()
        GateHub.feed(feed.resetClimbs())
    }

    private fun save(now: Long) {
        val r = rec ?: run { step(PhoneRide.Event.SaveFailed(ride.saveJob)); return }
        val job = ride.saveJob
        runCatching { r.event(EventRow(now, "stop")); store.finish(r, now) }
            .onSuccess { s -> rec = null; saved = s; _records.value = store.list(); step(PhoneRide.Event.Saved(job)); RideService.stop(ctx) }
            .onFailure { step(PhoneRide.Event.SaveFailed(job)); GateHub.say("保存失败：${it.message}") }
    }

    private fun recording() = ride.state == PhoneRide.State.RECORDING

    private fun tick(now: Long) {
        val g = GateHub.current
        // 定位质量 → 状态机（ACQUIRING 有了定位就开始记）
        val fix = feed.snap.fix?.takeIf { f -> lastFixAt?.let { now - it <= 3_000 } == true }
        val gps = when { fix == null -> PhoneRide.Gps.NONE; (fix.accM ?: 0.0) > 20 -> PhoneRide.Gps.WEAK; else -> PhoneRide.Gps.OK }
        if (ride.active && gps != ride.gps) {
            val wasAcq = ride.state == PhoneRide.State.ACQUIRING
            if (step(PhoneRide.Event.Gnss(gps)) && wasAcq && ride.state == PhoneRide.State.RECORDING) open(now)
        }
        // 仪表连上 / 断开
        if (g.connected != wasConnected) {
            wasConnected = g.connected
            if (g.connected) { feed.resend(); gaugeOffset = null }
            if (ride.active) {
                if (!g.connected && ride.on(PhoneRide.Event.GateLost) is Step.Ok) { step(PhoneRide.Event.GateLost); rec?.event(EventRow(now, "gate_down")) }
                if (g.connected && ride.gateLost) { step(PhoneRide.Event.GateBack); rec?.event(EventRow(now, "gate_up")) }
            }
            resubscribe()
        }
        val bike = (recMode ?: g.mode) == Mode.BIKE
        val climbState = feed.snap.climb?.phase?.code?.takeIf { bike }
        val row = (if (recording()) merger else shown).row(now, feed.snap, g.live, g.liveAt, climbState)
        val lm = g.liveModel?.takeIf { now - g.liveModelAt <= MODEL_FRESH_MS }
        if (recording()) {
            rec?.track(row)
            // model.csv：每秒一行，用这一秒拿到的最新 G,LM（同一条不重复写）
            if (bike && lm != null && g.liveModelAt != modelWrittenAt) {
                modelWrittenAt = g.liveModelAt
                rec?.model(ModelRow(now, lm.wbalJ, lm.zone, lm.tgtLo, lm.tgtHi, lm.shiftDir, lm.front, lm.rear, lm.tgtCad, lm.estPower))
            }
            rec?.flushIfDue(now)
        }
        publish(now, row)
    }

    private fun publish(now: Long, row: TrackRow? = _ui.value.now) {
        val r = rec
        _ui.value = RideUi(
            ride, r?.id, recMode ?: GateHub.current.mode ?: lastMode(),
            r?.rows ?: 0, r?.lastRow?.distM ?: 0.0, row, feed.snap.gradeQ, feeds?.running == true, feeds?.hasBaro == true, saved,
            feed.snap.climb?.takeIf { it.phase == ClimbPhase.CLIMBING || it.phase == ClimbPhase.SUMMIT },
            GateHub.current.let { g -> g.liveModel?.takeIf { now - g.liveModelAt <= MODEL_FRESH_MS } },
        )
    }

    private fun resubscribe() {
        val mode = recMode ?: GateHub.current.mode
        var mask = 0
        if (foreground || ride.active) mask = mask or Sub.LR
        if (ride.active && mode != Mode.BIKE) mask = mask or Sub.LG
        // 骑行模型：自行车模式前台或记录中（首页显示、写 model.csv）
        if ((foreground || ride.active) && mode == Mode.BIKE) mask = mask or Sub.LM
        GateHub.setSubscription(mask)
    }

    /** 手机定位、气压计：连着仪表或在记录时开（设计文档 C8「三模式一直发」），都没有就关，省电 */
    private fun refeeds() {
        val f = feeds ?: return
        if (linkUp || ride.active) f.start() else f.stop()
    }

    private fun rememberMode(m: Mode) { prefs().edit().putInt("last_mode", m.code).apply() }
    private fun lastMode() = Mode.of(prefs().getInt("last_mode", Mode.BIKE.code)) ?: Mode.BIKE
    private fun prefs() = ctx.getSharedPreferences("ride", Context.MODE_PRIVATE)
}
