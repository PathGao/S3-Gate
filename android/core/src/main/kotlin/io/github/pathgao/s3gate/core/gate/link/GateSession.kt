package io.github.pathgao.s3gate.core.gate.link

import io.github.pathgao.s3gate.core.gate.proto.BindState
import io.github.pathgao.s3gate.core.gate.proto.Caps
import io.github.pathgao.s3gate.core.gate.proto.DialList
import io.github.pathgao.s3gate.core.gate.proto.DialListCodec
import io.github.pathgao.s3gate.core.gate.proto.DialListRx
import io.github.pathgao.s3gate.core.gate.proto.GateCodec
import io.github.pathgao.s3gate.core.gate.proto.GateSettings
import io.github.pathgao.s3gate.core.gate.proto.GateIn
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.gate.proto.SensorKind
import io.github.pathgao.s3gate.core.state.Step

/**
 * 握手阶段（设计文档 4.5 `gate/link`）：
 *
 * ```
 * IDLE ─连接─▶ CONNECTING ─订阅完成─▶ SUBSCRIBED ─U,1（或 2 秒没等到）→ 发 #TM #SH─▶ HELLO ─G,H─▶ READY
 *                                                                                    └─2 秒没 G,H─▶ LEGACY（只用 MotoNav 原命令）
 * 任何阶段断开 ─▶ IDLE（传输层用 autoConnect 重连，第一次等 1 秒）
 * ```
 */
enum class Phase { IDLE, CONNECTING, SUBSCRIBED, HELLO, READY, LEGACY }

/** 传输层报上来的事 */
enum class TransportEvent { CONNECTING, SUBSCRIBED, DISCONNECTED }

/** 会话对界面公开的全部状态。真值在仪表：模式只认仪表回报（设计文档 D8） */
data class GateState(
    val phase: Phase = Phase.IDLE,
    /** 广播名，例如 S3-Gate-1A2B；传输层给 */
    val deviceName: String? = null,
    /** 最近一次 G,H。断开后保留，作为「最近一次的仪表信息」 */
    val hello: GateIn.Hello? = null,
    /** 仪表回报的当前模式（G,H 或 G,M）。没回报过是 null */
    val mode: Mode? = null,
    /** 已发 #SM、还没等到 G,M 的模式 */
    val pendingMode: Mode? = null,
    /** 三个模式当前表盘序号（G,H、G,D） */
    val dials: List<Int>? = null,
    /** 本次连接最近一条 V,；断开清掉 */
    val battery: GateIn.Battery? = null,
    /** 最近一次发 #TM 时手机的 UTC 毫秒 */
    val clockSentUtcMs: Long? = null,
    /** 已发 #SD、还没等到 G,D 的（模式, 表盘序号） */
    val pendingDial: Pair<Mode, Int>? = null,
    /** 仪表回报的配色（G,P）：(模式, 表盘序号) → 配色。只有回报过的才有；断开清掉 */
    val palettes: Map<Pair<Mode, Int>, Int> = emptyMap(),
    /** 已发 #SP、还没等到 G,P 的（模式, 表盘序号, 配色） */
    val pendingPalette: Triple<Mode, Int, Int>? = null,
    /** 仪表回报的设置（G,K）：键 → 协议值。只认回报；断开清掉 */
    val settings: Map<String, String> = emptyMap(),
    /** 收到了 #SK? 的结尾 G,KE */
    val settingsLoaded: Boolean = false,
    /** 已发 #SK、还没等到 G,K 的键 → 发出去的值 */
    val pendingSettings: Map<String, String> = emptyMap(),
    /** 仪表回报的传感器绑定（G,B）。只认回报；断开清掉 */
    val sensors: Map<SensorKind, SensorLink> = emptyMap(),
    /** 已发 #SB、还没等到 G,B 的类 → 要绑的 MAC（null = 解绑） */
    val pendingBind: Map<SensorKind, String?> = emptyMap(),
    /** 最近一条 G,LR（实时数据）；断开清掉 */
    val live: GateIn.Live? = null,
    /** 收到 [live] 时手机的单调时钟毫秒 */
    val liveAt: Long = 0,
    /** 最近一条 G,LM（骑行模型）和收到时刻；断开清掉 */
    val liveModel: GateIn.LiveModel? = null,
    val liveModelAt: Long = 0,
    /** 最近一条 D,（轮速累计米） */
    val wheelM: Int? = null,
    /** 现在对仪表的订阅掩码（发出去的 #SU）；断开清零 */
    val subscribed: Int = 0,
    /** 仪表当前地图表盘的样式（G,MS）；不是地图表盘或断开时 null */
    val mapStyle: GateIn.MapStyle? = null,
    /** 仪表回报的表盘列表（G,DL 拼齐，能力位 18）：模式 → 显示哪些、什么顺序。只认回报；断开清掉 */
    val dialLists: Map<Mode, DialList> = emptyMap(),
    /** 已发 #SL、还没等到 G,DL 的模式和发出去的列表（空 = 恢复默认） */
    val pendingDialList: Pair<Mode, List<Int>>? = null,
) {
    val connected get() = phase == Phase.READY || phase == Phase.LEGACY
    fun has(cap: Int) = phase == Phase.READY && hello?.has(cap) == true
}

/** 一类传感器在仪表那边的绑定：MAC（没绑定是 null）、连接状态 */
data class SensorLink(val mac: String?, val state: BindState)

/**
 * 和一台仪表的会话：握手、对时、切模式、选表盘和配色、改设置。纯逻辑，时间由调用方传入（[now] 是单调时钟毫秒），只在一个线程里调用。
 * 要发的消息进 [queue]，有新消息时调 [kick] 通知传输层来取；界面提示经 [notice]。
 */
class GateSession(
    private val appVersion: String,
    /** 手机墙上时间：UTC 毫秒和本地时区相对 UTC 的分钟 */
    private val wallClock: () -> Pair<Long, Int>,
    private val kick: () -> Unit = {},
    private val notice: (String) -> Unit = {},
    /** 每条解析好的仪表通知（记录、坡度管线用）。在调用 [onNotify] 的线程里同步调 */
    private val listener: (GateIn, Long) -> Unit = { _, _ -> },
) {
    val queue = GateTxQueue()
    var state = GateState(); private set

    private var subscribedAt = 0L
    private var helloAt = 0L
    private var pendingAt = 0L
    private var clockAt = 0L
    private var dialAt = 0L
    private var paletteAt = 0L
    private val settingAt = mutableMapOf<String, Long>()
    private val bindAt = mutableMapOf<SensorKind, Long>()
    private var dialListAt = 0L
    private val dialListRx = DialListRx()
    /** App 想要的订阅掩码：连上（READY）时发，断开后重连再发 */
    private var wantSub = 0

    fun setDeviceName(name: String?) { state = state.copy(deviceName = name) }

    fun onTransport(e: TransportEvent, now: Long) {
        when (e) {
            TransportEvent.CONNECTING -> state = state.copy(phase = Phase.CONNECTING)
            TransportEvent.SUBSCRIBED -> if (state.phase == Phase.CONNECTING) {
                state = state.copy(phase = Phase.SUBSCRIBED); subscribedAt = now
            }
            TransportEvent.DISCONNECTED -> {
                queue.clear()
                if (state.pendingMode != null) notice("和仪表的连接断了，模式没切成")
                else if (state.pendingDial != null || state.pendingPalette != null || state.pendingSettings.isNotEmpty() || state.pendingDialList != null) notice("和仪表的连接断了，改动没发成")
                state = state.copy(phase = Phase.IDLE, pendingMode = null, battery = null, pendingDial = null, palettes = emptyMap(),
                    pendingPalette = null, settings = emptyMap(), settingsLoaded = false, pendingSettings = emptyMap(),
                    sensors = emptyMap(), pendingBind = emptyMap(), live = null, liveAt = 0, liveModel = null, liveModelAt = 0, wheelM = null, subscribed = 0, mapStyle = null,
                    dialLists = emptyMap(), pendingDialList = null)
                dialListRx.clear()
                settingAt.clear()
                bindAt.clear()
            }
        }
    }

    fun onNotify(text: String, now: Long) {
        val m = GateCodec.parse(text)
        when (m) {
            GateIn.Verified -> when (state.phase) {
                // 订阅回调可能晚于 U,1 到达：U,1 本身就说明订阅成功了
                Phase.CONNECTING, Phase.SUBSCRIBED -> startHello(now)
                else -> {}  // MotoNav 原版会连发三次 U,1；握手已开始就不再理
            }
            is GateIn.Hello -> if (state.phase == Phase.HELLO || state.phase == Phase.LEGACY) {
                state = state.copy(phase = Phase.READY, hello = m, mode = m.mode, dials = m.dials, pendingMode = null)
                // 握手后拉设置和配色（设计文档 3.3）；能力位没有的不问
                if (m.has(Caps.SETTINGS)) send(GateCodec.SETTINGS_QUERY)
                if (m.has(Caps.PALETTE)) send(GateCodec.PALETTE_QUERY)
                if (m.has(Caps.SENSOR_BIND)) send(GateCodec.BIND_QUERY)
                if (m.has(Caps.DIAL_LIST)) send(DialListCodec.QUERY)
                if (m.has(Caps.SUBSCRIBE) && wantSub != 0) sendSub()
            }
            is GateIn.ModeIs -> {
                val p = state.pendingMode
                // 回报的不是我们要的模式：仪表上同时有人切了，以仪表为准
                if (p != null && p != m.mode) notice("仪表切到了${m.mode.label}模式")
                state = state.copy(mode = m.mode, pendingMode = null)
            }
            is GateIn.DialIs -> {
                val p = state.pendingDial
                if (p != null && p.first == m.mode && p.second != m.index) notice("仪表没换成这个表盘")
                state = state.copy(dials = state.dials?.toMutableList()?.also { it[m.mode.ordinal] = m.index },
                    pendingDial = p?.takeIf { it.first != m.mode })
            }
            is GateIn.PaletteIs -> {
                val p = state.pendingPalette
                val same = p != null && p.first == m.mode && p.second == m.index
                if (same && p!!.third != m.palette) notice("仪表没换成这套配色")
                state = state.copy(palettes = state.palettes + ((m.mode to m.index) to m.palette), pendingPalette = p?.takeIf { !same })
            }
            is GateIn.SettingIs -> {
                val want = state.pendingSettings[m.key]
                if (want != null && want != m.value) notice("仪表没接受这个值，还是 ${GateSettings.of(m.key)?.show(m.value) ?: m.value}")
                settingAt.remove(m.key)
                state = state.copy(settings = state.settings + (m.key to m.value), pendingSettings = state.pendingSettings - m.key)
            }
            GateIn.SettingsEnd -> state = state.copy(settingsLoaded = true)
            is GateIn.DialListPart -> dialListRx.feed(m)?.let { l ->
                val p = state.pendingDialList?.takeIf { it.first == m.mode }
                if (p != null && (if (p.second.isEmpty()) l.custom else l.items != p.second)) notice("仪表没完全照这个列表来，显示的是仪表现在的")
                state = state.copy(dialLists = state.dialLists + (m.mode to l), pendingDialList = state.pendingDialList?.takeIf { p == null })
            }
            GateIn.PalettesEnd, GateIn.MapWanted, GateIn.DialListsEnd -> {}   // G,MR 由 PhoneHub 处理（重发四色底图）
            is GateIn.MapStyle -> state = state.copy(mapStyle = m.takeIf { it.tok != 0 })
            is GateIn.Battery -> state = state.copy(battery = m)
            is GateIn.Bind -> {
                val want = state.pendingBind
                if (want.containsKey(m.kind) && want[m.kind] != m.mac) notice("仪表没换成这个${m.kind.label}传感器")
                bindAt.remove(m.kind)
                state = state.copy(sensors = state.sensors + (m.kind to SensorLink(m.mac, m.state)), pendingBind = want - m.kind)
            }
            is GateIn.Live -> state = state.copy(live = m, liveAt = now)
            is GateIn.Wheel -> state = state.copy(wheelM = m.meters)
            is GateIn.LiveModel -> state = state.copy(liveModel = m, liveModelAt = now)
            GateIn.BindsEnd, is GateIn.ResetDone, is GateIn.LiveG -> {}
            is GateIn.BulkAck, is GateIn.BulkMissing, is GateIn.Other, GateIn.AnswerCall, GateIn.WeatherWanted, GateIn.MusicQuery, is GateIn.MusicKey -> {}
        }
        listener(m, now)
    }

    /** 每 100 ms 左右调一次：握手超时、切模式超时、每小时对时 */
    fun tick(now: Long) {
        when (state.phase) {
            Phase.SUBSCRIBED -> if (now - subscribedAt >= HELLO_TIMEOUT_MS) startHello(now)
            Phase.HELLO -> if (now - helloAt >= HELLO_TIMEOUT_MS) {
                // 老固件报不了模式和表盘：上一次连接留下的值不能再当真
                state = state.copy(phase = Phase.LEGACY, hello = null, mode = null, dials = null)
                notice("仪表固件不认识 App 的扩展命令，只能用基本功能。请升级固件")
            }
            Phase.READY, Phase.LEGACY -> if (now - clockAt >= CLOCK_EVERY_MS) sendClock(now)
            else -> {}
        }
        if (state.pendingMode != null && now - pendingAt >= MODE_TIMEOUT_MS) {
            state = state.copy(pendingMode = null)
            notice("仪表没有回应，模式没变")
        }
        if (state.pendingDial != null && now - dialAt >= MODE_TIMEOUT_MS) {
            state = state.copy(pendingDial = null)
            notice("仪表没有回应，表盘没换")
        }
        if (state.pendingPalette != null && now - paletteAt >= MODE_TIMEOUT_MS) {
            state = state.copy(pendingPalette = null)
            notice("仪表没有回应，配色没换")
        }
        if (state.pendingDialList != null && now - dialListAt >= MODE_TIMEOUT_MS) {
            state = state.copy(pendingDialList = null)
            notice("仪表没有回应，表盘列表没改")
        }
        val lateBind = bindAt.filterValues { now - it >= MODE_TIMEOUT_MS }.keys
        if (lateBind.isNotEmpty()) {
            lateBind.forEach { bindAt.remove(it) }
            state = state.copy(pendingBind = state.pendingBind - lateBind)
            notice("仪表没有回应，传感器没换")
        }
        val late = settingAt.filterValues { now - it >= MODE_TIMEOUT_MS }.keys
        if (late.isNotEmpty()) {
            late.forEach { settingAt.remove(it) }
            state = state.copy(pendingSettings = state.pendingSettings - late)
            notice("仪表没有回应，设置没改")
        }
    }

    /** 用户切模式：发 #SM，等 G,M 才算数。拒绝时状态不变 */
    fun requestMode(m: Mode, now: Long): Step<GateState> {
        val why = when {
            state.phase == Phase.LEGACY -> "仪表固件太旧，不支持从手机切模式"
            state.phase != Phase.READY -> "仪表没连上"
            state.pendingMode != null -> "正在等仪表回应"
            state.mode == m -> "已经是${m.label}模式"
            else -> null
        }
        if (why != null) return Step.Rejected(why)
        state = state.copy(pendingMode = m); pendingAt = now
        send(GateCodec.mode(m))
        return Step.Ok(state)
    }

    /** 用户选表盘：发 #SD，等 G,D 才挪高亮 */
    fun requestDial(m: Mode, index: Int, now: Long): Step<GateState> {
        val why = extReady() ?: when {
            state.pendingDial != null -> "正在等仪表回应"
            state.dials?.getOrNull(m.ordinal) == index -> "已经是这个表盘"
            index !in 0..99 -> "表盘序号不对"
            else -> null
        }
        if (why != null) return Step.Rejected(why)
        state = state.copy(pendingDial = m to index); dialAt = now
        send(GateCodec.dial(m, index))
        return Step.Ok(state)
    }

    /** 用户选配色：发 #SP，等 G,P */
    fun requestPalette(m: Mode, index: Int, palette: Int, now: Long): Step<GateState> {
        val why = extReady() ?: when {
            state.hello?.has(Caps.PALETTE) != true -> "仪表固件不支持换配色"
            state.pendingPalette != null -> "正在等仪表回应"
            state.palettes[m to index] == palette -> "已经是这套配色"
            index !in 0..99 || palette !in 0..99 -> "配色不对"
            else -> null
        }
        if (why != null) return Step.Rejected(why)
        state = state.copy(pendingPalette = Triple(m, index, palette)); paletteAt = now
        send(GateCodec.palette(m, index, palette))
        return Step.Ok(state)
    }

    /** 用户改设置：发 #SK，显示的值等 G,K 回报才变（设计文档 S7「以 G,K 回报为准」） */
    fun setSetting(key: String, value: String, now: Long): Step<GateState> {
        val k = GateSettings.of(key)
        val why = extReady() ?: when {
            state.hello?.has(Caps.SETTINGS) != true -> "仪表固件不支持从手机改设置"
            k == null -> "不认识的设置：$key"
            !k.valid(value) -> "${k.label}的值不对"
            state.pendingSettings.containsKey(key) -> "正在等仪表回应"
            else -> null
        }
        if (why != null) return Step.Rejected(why)
        if (state.settings[key] == value) return Step.Ok(state)   // 和仪表上一样：不发
        state = state.copy(pendingSettings = state.pendingSettings + (key to value)); settingAt[key] = now
        send(GateCodec.setting(key, value))
        return Step.Ok(state)
    }

    /**
     * 表盘管理：发 #SL（分片），等 G,DL 拼齐才算数。[items] 空 = 恢复默认。仪表会清洗（去掉不认识的、重复的；一个主表盘都没有时用默认），
     * 当前表盘被取消时仪表换成列表里第一个主表盘并回报 G,D
     */
    fun requestDialList(m: Mode, items: List<Int>, now: Long): Step<GateState> {
        val why = extReady() ?: when {
            state.hello?.has(Caps.DIAL_LIST) != true -> "仪表固件不支持从手机管理表盘，请升级固件"
            state.pendingDialList != null -> "正在等仪表回应"
            items.size > DialListCodec.MAX || items.any { it !in 0..255 } -> "表盘列表不对"
            else -> null
        }
        if (why != null) return Step.Rejected(why)
        state = state.copy(pendingDialList = m to items); dialListAt = now
        DialListCodec.encode(m, items).forEach { queue.sendText(it) }
        kick()
        return Step.Ok(state)
    }

    /** S6 绑定传感器：发 #SB，等 G,B（设计文档 D2：仪表只连这个 MAC）。[mac] = null 是解绑 */
    fun requestBind(kind: SensorKind, mac: String?, name: String?, now: Long): Step<GateState> {
        val why = extReady() ?: when {
            state.hello?.has(Caps.SENSOR_BIND) != true -> "仪表固件不支持绑定传感器"
            state.pendingBind.containsKey(kind) -> "正在等仪表回应"
            mac != null && runCatching { GateCodec.bind(kind, mac) }.isFailure -> "MAC 地址不对"
            mac == null && state.sensors[kind]?.mac == null -> "${kind.label}本来就没绑定"
            else -> null
        }
        if (why != null) return Step.Rejected(why)
        val m = mac?.uppercase()
        state = state.copy(pendingBind = state.pendingBind + (kind to m)); bindAt[kind] = now
        send(if (m != null) GateCodec.bind(kind, m, name) else GateCodec.unbind(kind))
        return Step.Ok(state)
    }

    /**
     * App 要的实时数据（#SU 掩码，设计文档 6.3：App 前台或记录中订阅，退后台不记录时发 0）。
     * 值变了且仪表支持才发；断开后重连在 G,H 之后补发
     */
    fun setSubscription(mask: Int) {
        wantSub = mask
        if (state.has(Caps.SUBSCRIBE) && state.subscribed != mask) sendSub()
    }

    private fun sendSub() { send(GateCodec.subscribe(wantSub)); state = state.copy(subscribed = wantSub) }

    /** 开始记录：仪表行程计数器清零（#SR,1，设计文档 2.5）。仪表不支持扩展时返回 false */
    fun resetTrip(): Boolean {
        if (state.phase != Phase.READY) return false
        send(GateCodec.reset(1)); return true
    }

    /**
     * 手机数据推送（#v #p 是原命令，LEGACY 也发；#SG #CG 是扩展，READY 才发）。没连上丢掉：
     * 这些是 1 Hz 的状态，重连后下一秒就有新的
     */
    fun feed(msg: String) {
        val ext = msg.startsWith("#S") || msg.startsWith("#C")
        if (if (ext) state.phase == Phase.READY else state.connected) send(msg)
    }

    /**
     * 'B' 文字图片 / 'M' 大块数据的分片（B5）。[key] 相同的还没发出的旧分片作废（协议 2.14「同一栏还没发出去的旧片会被新图作废」，
     * 2.15 同类型新数据作废旧片）；[summary] 记进协议日志（只记在第一片上）。[ext] 为真时只在 READY 发（新栏 12–15、'M' 新类型）
     */
    fun sendBinary(key: String, chunks: List<ByteArray>, summary: String, ext: Boolean = false) {
        if (if (ext) state.phase != Phase.READY else !state.connected) return
        queue.dropBinary(key)
        chunks.forEachIndexed { i, c -> queue.sendBinary(c, key, if (i == 0) summary else null) }
        kick()
    }

    /**
     * 排在二进制道后面的文字：等前面的图片发完才发（例如 `#SN` 要在栏 12、13 的图之后到，天气 `#WX #W` 在图片之后，协议 2.9）。
     * 二进制道空时等于马上发。[ext] 同 [sendBinary]
     */
    fun sendAfterBinary(msg: String, ext: Boolean = false) {
        if (if (ext) state.phase != Phase.READY else !state.connected) return
        if (queue.binaryEmpty) queue.sendText(msg) else queue.sendTextAfterBinary(msg)
        kick()
    }

    /**
     * devlink 下行命令（docs/devlink.md 第 2 节）：`#DL,<json>` 走文字道。内容和长度由调用方校验过。
     * 没连上返回 false（丢掉，不排队：Mac 那边靠圆屏的 ack 判断有没有到）
     */
    fun sendDevlink(text: String): Boolean {
        if (!state.connected) return false
        send(text); return true
    }

    private fun extReady(): String? = when {
        state.phase == Phase.LEGACY -> "仪表固件太旧，不支持从手机改"
        state.phase != Phase.READY -> "仪表没连上"
        else -> null
    }

    /** 手机时区变了：马上对一次时（设计文档 D7） */
    fun onTimeZoneChanged(now: Long) { if (state.connected || state.phase == Phase.HELLO) sendClock(now) }

    private fun startHello(now: Long) {
        // #TM 是 S3-Gate 原有命令，不认扩展的固件也认，所以先发（设计文档 4.2 补发表：#TM → #SH）
        sendClock(now)
        send(GateCodec.hello(appVersion))
        state = state.copy(phase = Phase.HELLO); helloAt = now
    }

    private fun sendClock(now: Long) {
        val (utcMs, tz) = wallClock()
        send(GateCodec.clock(utcMs / 1000, tz))
        state = state.copy(clockSentUtcMs = utcMs); clockAt = now
    }

    private fun send(msg: String) { queue.sendText(msg); kick() }

    companion object {
        const val HELLO_TIMEOUT_MS = 2_000L
        const val MODE_TIMEOUT_MS = 2_000L
        const val CLOCK_EVERY_MS = 3_600_000L
    }
}
