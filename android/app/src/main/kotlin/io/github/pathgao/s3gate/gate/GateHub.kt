package io.github.pathgao.s3gate.gate

import android.Manifest
import android.annotation.SuppressLint
import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import android.os.SystemClock
import io.github.pathgao.s3gate.BuildConfig
import io.github.pathgao.s3gate.core.gate.log.LogLine
import io.github.pathgao.s3gate.core.gate.log.ProtoLog
import io.github.pathgao.s3gate.core.gate.link.GateSession
import io.github.pathgao.s3gate.core.gate.link.GateState
import io.github.pathgao.s3gate.core.gate.link.TransportEvent
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.gate.proto.SensorKind
import io.github.pathgao.s3gate.core.state.Step
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import java.util.TimeZone

/** 传输层报给会话的入口。只在 [GateHub.dispatcher] 里调用 */
interface GatePort {
    fun onTransport(e: TransportEvent)
    fun onNotify(text: String)
    /** 下一条要写的字节，没有就 null */
    fun nextWrite(): ByteArray?
}

/** 一条到仪表的链路：真 BLE（[io.github.pathgao.s3gate.link.ble.BleGateTransport]）或 debug 包的假仪表 */
interface GateTransport {
    fun start()
    fun stop()
    /** 队列里有新消息了 */
    fun kick()
}

/** 记住的仪表 */
data class BoundGate(val address: String, val name: String?)

/**
 * 进程内唯一持有仪表会话的地方（设计文档 4.2 的 GateLink + GateState）。会话和传输层的状态只在 [dispatcher] 里读写；
 * 界面只读 [state]、调 [requestMode] 这类方法。
 */
@OptIn(ExperimentalCoroutinesApi::class)
@SuppressLint("StaticFieldLeak")  // 只存 applicationContext
object GateHub {
    val dispatcher: CoroutineDispatcher = Dispatchers.Default.limitedParallelism(1)
    private val scope = CoroutineScope(SupervisorJob() + dispatcher)

    private lateinit var ctx: Context
    private val session = GateSession(BuildConfig.VERSION_NAME, ::wallClock, kick = { transport?.kick() }, notice = ::notice,
        listener = { m, t -> io.github.pathgao.s3gate.ride.RideHub.onGate(m, t); io.github.pathgao.s3gate.phone.PhoneHub.onGate(m, t) })
    private var transport: GateTransport? = null
    private var ticker: Job? = null

    private val _state = MutableStateFlow(GateState())
    val state: StateFlow<GateState> = _state.asStateFlow()

    private val _bound = MutableStateFlow<BoundGate?>(null)
    /** 记住的真仪表（CDM 关联过的） */
    val bound: StateFlow<BoundGate?> = _bound.asStateFlow()

    private val _fake = MutableStateFlow(false)
    /** 正连着 debug 包的假仪表 */
    val fake: StateFlow<Boolean> = _fake.asStateFlow()

    private val _notice = MutableStateFlow<String?>(null)
    /** 给界面的一句提示（被拒的操作、超时），3 秒后由界面清掉 */
    val notice: StateFlow<String?> = _notice.asStateFlow()
    fun clearNotice() { _notice.value = null }

    /** 刚关联了一台仪表，连上后要走一次首次设置（S3） */
    private val _setupPending = MutableStateFlow(false)
    val setupPending: StateFlow<Boolean> = _setupPending.asStateFlow()
    fun setupShown() { _setupPending.value = false }

    /** 协议日志（S19）：只在 [dispatcher] 里写，界面读 [logLines] */
    private val log = ProtoLog()
    private var logPublished = -1L
    private val _logLines = MutableStateFlow<List<LogLine>>(emptyList())
    val logLines: StateFlow<List<LogLine>> = _logLines.asStateFlow()

    private val port = object : GatePort {
        override fun onTransport(e: TransportEvent) { session.onTransport(e, now()); publish() }
        override fun onNotify(text: String) {
            log.add(System.currentTimeMillis(), false, text.trim())
            session.onNotify(text, now()); publish()
        }
        override fun nextWrite(): ByteArray? {
            val b = session.queue.next() ?: return null
            val t = session.queue.lastText
            val sum = session.queue.lastSummary
            // 二进制只在第一片记一行摘要（'B' 的摘要格式和 tools/preview.sh --replay 认的一样），后续片不记
            when {
                t != null -> log.add(System.currentTimeMillis(), true, t)
                sum != null -> log.add(System.currentTimeMillis(), true, sum)
            }
            return b
        }
    }

    fun init(c: Context) {
        if (::ctx.isInitialized) return
        ctx = c.applicationContext
        DialCatalog.init(ctx)
        io.github.pathgao.s3gate.ride.RideHub.init(ctx)
        io.github.pathgao.s3gate.phone.PhoneHub.init(ctx)
        io.github.pathgao.s3gate.phone.MusicSpectrum.init(ctx)
        io.github.pathgao.s3gate.flavor.Flavor.init(ctx)
        val p = prefs()
        _bound.value = p.getString(KEY_ADDR, null)?.let { BoundGate(it, p.getString(KEY_NAME, null)) }
        autoStart()
    }

    /** CDM 关联成功：记住，起前台服务去连 */
    fun bind(address: String, name: String?) {
        prefs().edit().putString(KEY_ADDR, address).putString(KEY_NAME, name).apply()
        _bound.value = BoundGate(address, name)
        _setupPending.value = true
        stopFake()
        GateService.start(ctx)
    }

    /**
     * 用户手动断开了（通知栏、仪表页的「断开」）：停前台服务，不再在后台找仪表，App 照常用（导航在手机上继续）。
     * 只记在内存里：点「连接」、或退出后重新打开 App 就恢复自动连
     */
    private val _off = MutableStateFlow(false)
    val off: StateFlow<Boolean> = _off.asStateFlow()

    /** 记住了仪表、没手动断开、权限齐：起前台服务去连 */
    private fun autoStart() { if (_bound.value != null && !_off.value && canConnect()) GateService.start(ctx) }

    fun disconnect() {
        _off.value = true
        GateService.stop(ctx)
    }

    fun connect() {
        _off.value = false
        autoStart()
    }

    /**
     * 退出（通知栏、仪表页的按钮）：停导航、断开仪表，界面收到 [quitting] 后关掉自己。
     * 记住的仪表不清，下次打开 App 由 [resume] 重新连。手机自己的骑行记录有单独的通知和按钮，这里不动
     */
    fun quit() {
        io.github.pathgao.s3gate.phone.PhoneHub.stopNav()
        GateService.stop(ctx)
        _off.value = false
        _quitting.tryEmit(Unit)
    }
    private val _quitting = kotlinx.coroutines.flow.MutableSharedFlow<Unit>(extraBufferCapacity = 1)
    val quitting: kotlinx.coroutines.flow.SharedFlow<Unit> = _quitting

    /** 打开 App 时（MainActivity）：记住了仪表就连上；退出过以后再打开也走这里，手动断开着就不连 */
    fun resume() = autoStart()

    /** 忘记这台仪表：断开、停服务、清掉记住的地址 */
    fun forget() {
        prefs().edit().clear().apply()
        _bound.value = null
        GateService.stop(ctx)
    }

    /** GateService 调：开真 BLE 链路 */
    internal fun startBle() {
        val b = _bound.value ?: return
        scope.launch {
            if (_fake.value) return@launch
            session.setDeviceName(b.name)
            attach(io.github.pathgao.s3gate.link.ble.BleGateTransport(ctx, b.address, port, dispatcher))
        }
    }

    internal fun stopBle() { scope.launch { if (!_fake.value) detach() } }

    /** debug 包：连假仪表（设计文档 S19「连接假仪表」） */
    fun startFake() {
        val t = DebugGate.transport(port, dispatcher) ?: return
        if (_bound.value != null) GateService.stop(ctx)
        _setupPending.value = true
        scope.launch {
            detach()
            _fake.value = true
            mtu = 517
            session.setDeviceName(DebugGate.NAME)
            attach(t)
        }
    }

    /** debug 包截图用：假仪表断开 / 再连上（不解绑），看地图页的断连小条（oil-ui 评审 V13） */
    fun fakeLink(up: Boolean) {
        scope.launch {
            if (!_fake.value) return@launch
            if (up) DebugGate.transport(port, dispatcher)?.let { session.setDeviceName(DebugGate.NAME); attach(it) } else detach()
        }
    }

    fun stopFake() {
        scope.launch {
            if (!_fake.value) return@launch
            detach(); _fake.value = false
            autoStart()
        }
    }

    fun requestMode(m: Mode) = act { session.requestMode(m, now()) }

    /** S6 绑定 / 解绑传感器：#SB，等 G,B */
    fun requestBind(kind: SensorKind, mac: String?, name: String?) = act { session.requestBind(kind, mac, name, now()) }

    /** 以下几个只在 [dispatcher] 里调（RideHub）：推送、订阅、清零 */
    internal fun feed(msgs: List<String>) { msgs.forEach(session::feed); if (msgs.isNotEmpty()) publish() }
    internal fun setSubscription(mask: Int) { session.setSubscription(mask); publish() }
    internal fun resetTrip(): Boolean = session.resetTrip()
    /** B5 的 'B' 图片、'M' 大块数据（PhoneHub） */
    internal fun sendBinary(key: String, chunks: List<ByteArray>, summary: String, ext: Boolean = false) { session.sendBinary(key, chunks, summary, ext); publish() }
    internal fun sendAfterBinary(msg: String, ext: Boolean = false) { session.sendAfterBinary(msg, ext); publish() }
    internal fun binaryIdle() = session.queue.binaryEmpty
    /** 二进制道里还有没发出的 [key]（例如 "M3"）分片 */
    internal fun binaryQueued(key: String) = session.queue.hasBinary(key)
    /** 协商到的 ATT MTU：真 BLE 由 BleGateTransport 写，假仪表按 517 */
    @Volatile internal var mtu = 23
    /** 现在的会话状态（[dispatcher] 里读，比 [state] 新） */
    internal val current: GateState get() = session.state

    /** 原样写给仪表的一条文字（已校验，每条都要到）。没连上返回 false */
    suspend fun sendRaw(text: String): Boolean = kotlinx.coroutines.withContext(dispatcher) { session.sendRaw(text).also { publish() } }

    /** S5 选表盘：#SD，等 G,D */
    fun requestDial(m: Mode, index: Int) = act { session.requestDial(m, index, now()) }

    /** S5 选配色：#SP，等 G,P */
    fun requestPalette(m: Mode, index: Int, palette: Int) = act { session.requestPalette(m, index, palette, now()) }

    /** S7 改设置：#SK，显示的值等 G,K */
    fun setSetting(key: String, value: String) = act { session.setSetting(key, value, now()) }

    /** 表盘管理：仪表上显示哪些表盘、按什么顺序（#SL，等 G,DL）；空列表 = 恢复默认 */
    fun requestDialList(m: Mode, items: List<Int>) = act { session.requestDialList(m, items, now()) }

    private fun act(f: () -> Step<GateState>) {
        scope.launch {
            val r = f()
            if (r is Step.Rejected) notice(r.why)
            publish()
        }
    }

    /** 协议日志清空 */
    fun clearLog() { scope.launch { log.clear(); publishLog() } }

    /** 协议日志导出成 tools/preview.sh --replay 读的文本 */
    suspend fun exportLog(): String = kotlinx.coroutines.withContext(dispatcher) {
        val s = session.state
        ProtoLog.export(log.snapshot(), java.time.ZoneId.systemDefault(), listOf(
            "导出时间 ${java.time.LocalDateTime.now().withNano(0)}",
            "App ${BuildConfig.VERSION_NAME}${if (BuildConfig.DEBUG) " debug" else ""}；仪表 ${s.deviceName ?: "--"}，固件 ${s.hello?.firmware ?: "--"}",
        ))
    }

    /** debug 包验收用：协议日志写到 cache/protolog.log（adb run-as 取） */
    internal fun dumpLog() = scope.launch { java.io.File(ctx.cacheDir, "protolog.log").writeText(exportLog()) }

    /** 手机时区变了（GateService 收 ACTION_TIMEZONE_CHANGED） */
    fun onTimeZoneChanged() { scope.launch { session.onTimeZoneChanged(now()); publish() } }

    /** 连接要的运行时权限：Android 12 起是「附近的设备」 */
    fun canConnect() = Build.VERSION.SDK_INT < 31 || ctx.checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED

    private fun attach(t: GateTransport) {
        transport = t
        t.start()
        io.github.pathgao.s3gate.ride.RideHub.onLink(true)
        ticker = scope.launch { while (isActive) { session.tick(now()); publish(); publishLog(); delay(100) } }
    }

    private fun detach() {
        ticker?.cancel(); ticker = null
        transport?.stop(); transport = null
        session.onTransport(TransportEvent.DISCONNECTED, now())
        session.setDeviceName(null)
        io.github.pathgao.s3gate.ride.RideHub.onLink(false)
        publish(); publishLog()
    }

    private fun publish() { _state.value = session.state }
    /** 日志最多 10 次/秒推给界面（复制一份环形缓冲） */
    private fun publishLog() { if (log.version != logPublished) { logPublished = log.version; _logLines.value = log.snapshot() } }
    private fun notice(s: String) { _notice.value = s }
    /** 别的模块（记录）给界面的一句提示 */
    internal fun say(s: String) { _notice.value = s }
    internal fun now() = SystemClock.elapsedRealtime()
    private fun wallClock(): Pair<Long, Int> {
        val t = System.currentTimeMillis()
        return t to TimeZone.getDefault().getOffset(t) / 60_000
    }

    private fun prefs() = ctx.getSharedPreferences("gate", Context.MODE_PRIVATE)
    private const val KEY_ADDR = "address"
    private const val KEY_NAME = "name"
}
