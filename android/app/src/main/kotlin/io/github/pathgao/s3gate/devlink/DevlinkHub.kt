package io.github.pathgao.s3gate.devlink

import android.annotation.SuppressLint
import android.content.Context
import android.util.Log
import com.hivemq.client.mqtt.MqttClient
import com.hivemq.client.mqtt.MqttGlobalPublishFilter
import com.hivemq.client.mqtt.datatypes.MqttQos
import com.hivemq.client.mqtt.mqtt3.Mqtt3AsyncClient
import io.github.pathgao.s3gate.core.devlink.Devlink
import io.github.pathgao.s3gate.core.devlink.DirStore
import io.github.pathgao.s3gate.core.devlink.Outbox
import io.github.pathgao.s3gate.gate.GateHub
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.future.await
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull
import java.io.File
import java.util.concurrent.TimeUnit

/** MQTT 这一侧的状态 */
enum class MqttLink { OFF, CONNECTING, UP }

/** 「开发调试」页那一行状态 */
data class DevlinkStatus(
    val link: MqttLink = MqttLink.OFF,
    /** 排队等发的上行帧（内存 + 盘上） */
    val queued: Int = 0,
    /** 排队满了丢掉的上行帧（本次打开 App 以来） */
    val dropped: Long = 0,
    /** 丢掉的下行命令：不是 JSON、太长、仪表没连上 */
    val downDropped: Int = 0,
    /** 没连上的原因（设置不对、服务器拒绝、断网） */
    val why: String? = null,
)

/**
 * devlink 中转（docs/devlink.md 第 3 节）：仪表的 0x01 帧原样发到 `s3g/<id>/up`，`s3g/<id>/down` 收到的 JSON 加 `#DL,` 写给仪表。
 * 跟着 [io.github.pathgao.s3gate.gate.GateService] 起停（不新起服务），设置里「开发调试」打开才连。
 *
 * ```
 * BLE 通知(0x01) ─up()─▶ Outbox ─drain─▶ publish QoS1 ─PUBACK─▶ ack
 *                         └ 没连上 MQTT 时写盘，连上后按顺序补发
 * MQTT down ─校验(JSON、长度 ≤ MTU−3)─▶ GateHub.sendDevlink("#DL,…") ─文字道─▶ BLE 写
 * ```
 * 状态只在 [scope]（单线程）里读写；HiveMQ 的回调先切回来。
 */
@OptIn(ExperimentalCoroutinesApi::class)
@SuppressLint("StaticFieldLeak")  // 只存 applicationContext
object DevlinkHub {
    private const val TAG = "devlink"
    /** 一批最多同时在路上的帧：等 PUBACK 一来一回太慢（VPS 往返上百毫秒），一批发出去再一起等 */
    private const val WINDOW = 32

    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.IO.limitedParallelism(1))
    private lateinit var ctx: Context
    private lateinit var outbox: Outbox

    private val _config = MutableStateFlow(DevlinkConfig())
    val config: StateFlow<DevlinkConfig> = _config.asStateFlow()

    private val _status = MutableStateFlow(DevlinkStatus())
    val status: StateFlow<DevlinkStatus> = _status.asStateFlow()

    private var running = false
    private var client: Mqtt3AsyncClient? = null
    private var id: String? = null
    /** MQTT 连着 */
    private var online = false
    /** 每次新建客户端加一：旧客户端晚到的回调不认 */
    @Volatile private var gen = 0
    private var draining = false
    private var downDropped = 0
    private var why: String? = null
    private var bleWatch: Job? = null

    fun init(c: Context) {
        if (::ctx.isInitialized) return
        ctx = c.applicationContext
        _config.value = DevlinkConfig.load(ctx)
        scope.launch {
            outbox = Outbox(DirStore(File(ctx.filesDir, "devlink-outbox")))
            publishStatus()
        }
    }

    /** GateService 起来了 */
    fun start() { scope.launch { running = true; connect() } }

    /** GateService 停了 */
    fun stop() { scope.launch { running = false; disconnect() } }

    /** 设置页保存：存盘，按新设置重连 */
    fun save(c: DevlinkConfig) {
        DevlinkConfig.save(ctx, c)
        _config.value = c
        scope.launch { disconnect(); connect() }
    }

    /**
     * BLE 通知里首字节 0x01 的帧（任何线程）。没打开时直接丢掉，也不进文字解析。
     * 帧记下来自哪台仪表（现在连着的那台），补发时发到它自己的主题，不管那时绑的是哪台
     */
    fun up(frame: ByteArray) {
        if (!_config.value.enabled) return
        val b = frame.copyOf()
        val src = Devlink.deviceId(GateHub.current.deviceName)
        scope.launch {
            if (!running || !::outbox.isInitialized) return@launch
            val dev = src ?: id ?: return@launch
            outbox.offer(dev, b, persist = !online)
            publishStatus()
            drain()
        }
    }

    /** 「发给仪表」：把热点名和密码发给仪表（`#DL,{"op":"wifi",…}`），不经过 MQTT。返回给用户看的一句话 */
    suspend fun sendWifi(ssid: String, pass: String): String {
        if (ssid.isEmpty()) return "先填热点名"
        _config.value = _config.value.copy(wifiSsid = ssid, wifiPass = pass).also { DevlinkConfig.save(ctx, it) }
        return when (val r = Devlink.downlink(Devlink.wifi(ssid, pass), GateHub.mtu)) {
            is Devlink.Down.Rejected -> "没发：${r.why}"
            is Devlink.Down.Ok -> if (GateHub.sendDevlink(r.text)) "已发给仪表" else "仪表没连上，没发"
        }
    }

    private fun connect() {
        if (!running || client != null) return
        val c = _config.value
        if (!c.enabled) { why = null; online = false; publishStatus(); return }
        val devId = Devlink.deviceId(GateHub.bound.value?.name ?: GateHub.current.deviceName)
        why = when {
            devId == null -> "仪表名字不是 S3-Gate-XXXX，取不到编号"
            c.host.isBlank() -> "没填服务器地址"
            c.port !in 1..65535 -> "端口不对"
            else -> null
        }
        val tls = if (why == null) runCatching { DevlinkTls.of(c.pin, c.caPem) }.onFailure { why = it.message }.getOrNull() else null
        if (why != null || tls == null || devId == null) { publishStatus(); return }
        id = devId
        val g = ++gen

        val cl = MqttClient.builder().useMqttVersion3()
            .identifier("s3g-app-$devId")
            .serverHost(c.host.trim()).serverPort(c.port)
            .sslConfig().trustManagerFactory(tls.trust).hostnameVerifier(tls.hostname).applySslConfig()
            // 断网、服务器重启都由它自己重连：1 秒起，每次翻倍，最长 60 秒
            .automaticReconnect().initialDelay(1, TimeUnit.SECONDS).maxDelay(60, TimeUnit.SECONDS).applyAutomaticReconnect()
            .addConnectedListener { scope.launch { if (g == gen) onConnected(devId) } }
            .addDisconnectedListener { e ->
                // 换了设置或停了以后，旧客户端别再自己重连（同一个客户端 id 会把新连接顶掉）
                if (g != gen) e.reconnector.reconnect(false)
                else scope.launch { if (g == gen) onDisconnected(e.cause) }
            }
            .buildAsync()
        client = cl
        cl.publishes(MqttGlobalPublishFilter.ALL) { p -> val b = p.payloadAsBytes; scope.launch { onDown(b) } }
        why = null; publishStatus()
        cl.connectWith()
            .cleanSession(true)   // App 下线期间的下行命令不留：车上的情况已经变了，Mac 重新发
            .keepAlive(30)
            .simpleAuth().username(c.user).password(c.pass.toByteArray(Charsets.UTF_8)).applySimpleAuth()
            .willPublish().topic(Devlink.appTopic(devId)).payload(Devlink.APP_OFFLINE.toByteArray()).qos(MqttQos.AT_LEAST_ONCE).retain(true).applyWillPublish()
            .send()
            .whenComplete { _, e -> if (e != null) scope.launch { if (client === cl) { why = reason(e); publishStatus() } } }

        // 仪表连上、断开时更新保留的 App 状态
        bleWatch?.cancel()
        bleWatch = scope.launch { GateHub.state.map { it.connected }.distinctUntilChanged().collect { if (online) publishApp() } }
    }

    private suspend fun disconnect() {
        bleWatch?.cancel(); bleWatch = null
        gen++
        val cl = client ?: run { online = false; publishStatus(); return }
        client = null
        if (online) id?.let { i ->
            // 主动断开不会触发遗嘱：自己先把 App 状态改成离线
            withTimeoutOrNull(2_000) { runCatching { cl.publishWith().topic(Devlink.appTopic(i)).payload(Devlink.APP_OFFLINE.toByteArray()).qos(MqttQos.AT_LEAST_ONCE).retain(true).send().await() } }
        }
        withTimeoutOrNull(2_000) { runCatching { cl.disconnect().await() } }
        online = false
        if (::outbox.isInitialized) outbox.persistAll()
        publishStatus()
    }

    private fun onConnected(devId: String) {
        if (client == null) return
        online = true; why = null
        client?.subscribeWith()?.topicFilter(Devlink.downTopic(devId))?.qos(MqttQos.AT_LEAST_ONCE)?.send()
        publishApp()
        publishStatus()
        drain()
    }

    private fun onDisconnected(cause: Throwable?) {
        online = false
        why = cause?.let(::reason)
        if (::outbox.isInitialized) outbox.persistAll()
        publishStatus()
    }

    private fun publishApp() {
        val i = id ?: return
        client?.publishWith()?.topic(Devlink.appTopic(i))?.qos(MqttQos.AT_LEAST_ONCE)?.retain(true)
            ?.payload(Devlink.appStatus(GateHub.current.connected, System.currentTimeMillis() / 1000).toByteArray())?.send()
    }

    /**
     * 按顺序补发：一批 [WINDOW] 帧发出去，全部 PUBACK 了才从发件箱删；有一帧失败就停，等下次连上从这批开头重发（QoS 1 允许重复）。
     * 每帧发到记录里那台仪表的主题
     */
    private fun drain() {
        if (draining || !online || !::outbox.isInitialized) return
        val cl = client ?: return
        draining = true
        scope.launch {
            try {
                while (online && client === cl) {
                    val batch = outbox.peek(WINDOW)
                    if (batch.isEmpty()) break
                    val sent = batch.map { f -> cl.publishWith().topic(Devlink.upTopic(f.dev)).qos(MqttQos.AT_LEAST_ONCE).payload(f.bytes).send() }
                    val ok = runCatching { sent.forEach { it.await() } }.isSuccess
                    if (!ok) break
                    outbox.ack(batch.last().seq)
                    publishStatus()
                }
            } finally { draining = false; publishStatus() }
        }
    }

    private suspend fun onDown(payload: ByteArray) {
        val json = String(payload, Charsets.UTF_8)
        val why = when (val r = Devlink.downlink(json, GateHub.mtu)) {
            is Devlink.Down.Rejected -> r.why
            is Devlink.Down.Ok -> if (GateHub.sendDevlink(r.text)) null else "仪表没连上"
        }
        if (why != null) {
            downDropped++
            Log.w(TAG, "下行命令丢弃（$why）：${json.take(200)}")
            publishStatus()
        }
    }

    private fun reason(e: Throwable): String {
        val m = generateSequence(e) { it.cause }.mapNotNull { it.message }.firstOrNull() ?: e.javaClass.simpleName
        return when {
            "NOT_AUTHORIZED" in m || "BAD_USER_NAME_OR_PASSWORD" in m -> "账号或密码不对"
            "指纹" in m -> m
            "CertPath" in m || "PKIX" in m || "Trust anchor" in m || "certificate" in m.lowercase() -> "服务器证书不受信任，检查 CA 证书或指纹"
            "Hostname" in m || "hostname" in m -> "服务器证书上的名字和地址对不上"
            else -> m.take(80)
        }
    }

    private fun publishStatus() {
        _status.value = DevlinkStatus(
            link = when { !_config.value.enabled || !running || client == null -> MqttLink.OFF; online -> MqttLink.UP; else -> MqttLink.CONNECTING },
            queued = if (::outbox.isInitialized) outbox.size else 0,
            dropped = if (::outbox.isInitialized) outbox.dropped else 0,
            downDropped = downDropped,
            why = why ?: if (_config.value.enabled && !running) "没记住仪表，中转没启动" else null,
        )
    }
}
