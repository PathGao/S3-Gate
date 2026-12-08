package io.github.pathgao.s3gate.gate

import io.github.pathgao.s3gate.core.fake.FakeGate
import io.github.pathgao.s3gate.core.gate.link.TransportEvent
import io.github.pathgao.s3gate.core.gate.proto.Mode
import io.github.pathgao.s3gate.core.gate.proto.SensorKind
import io.github.pathgao.s3gate.ride.FoundSensor
import kotlinx.coroutines.isActive
import kotlin.math.roundToInt
import kotlin.math.sin
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

/**
 * debug 包的假仪表（设计文档第 7 节）：core 的 [FakeGate] 加上像真 BLE 的延迟。模拟器没有蓝牙，靠它走通全部页面。
 * release 包里同名对象的 [available] 是 false。
 */
object DebugGate {
    const val available = true
    const val NAME = "S3-Gate-FA4E（假仪表）"

    private var gate: FakeGate? = null

    /** 假仪表的选项，下次连接时生效 */
    var legacy = false
    var ignoreMode = false
    /** 装作上一版固件：不报能力位 15（全彩帧 4 位类别），手机发 fmt 1 */
    var noClassFrames = false

    fun transport(port: GatePort, dispatcher: CoroutineDispatcher): GateTransport =
        FakeTransport(port, dispatcher, newGate().also { g -> gate = g; g.classFrames = !noClassFrames; FAKE.forEach { g.sensorsNearby += it.mac } })

    /** 表盘数、配色、侧页照打包进 App 的清单（和真固件一致）；清单没打包时用 FakeGate 的默认值 */
    private fun newGate(): FakeGate {
        val all = DialCatalog.dials
        if (all.isEmpty()) return FakeGate(legacy = legacy, ignoreMode = ignoreMode)
        return FakeGate(legacy = legacy, ignoreMode = ignoreMode,
            dialCounts = Mode.entries.map { m -> all.count { it.mode == m } },
            paletteCounts = all.filter { it.palettes >= 2 }.associate { (it.mode.code to it.index) to it.palettes },
            sidePages = all.filter { it.side }.map { it.mode.code to it.index }.toSet(),
            // 默认表盘列表照固件：正式表盘（主表盘和侧页）按编号，Beta 不放（固件的侧页位置略有不同，假仪表不讲究）
            defaultLists = Mode.entries.map { m -> DialCatalog.listable(m).filter { !it.beta }.map { it.index } })
    }

    /** 模拟在仪表上点按换配色：仪表推 G,P */
    fun tapPaletteOnDevice(m: Mode, index: Int, dispatcher: CoroutineDispatcher) {
        val g = gate ?: return
        CoroutineScope(dispatcher).launch { g.tapPalette(m.code, index) }
    }

    /** 模拟在仪表菜单里点中间大图提交：仪表推 G,M（模式变了）和 G,D */
    fun commitOnDevice(m: Mode, dial: Int, dispatcher: CoroutineDispatcher) {
        val g = gate ?: return
        CoroutineScope(dispatcher).launch { g.commitFromMenu(m, dial) }
    }

    /** 模拟仪表上的 `T,` 操作（B5：来电接听、要天气、音乐页按钮） */
    fun tapOnDevice(t: String, dispatcher: CoroutineDispatcher) {
        val g = gate ?: return
        CoroutineScope(dispatcher).launch { g.userTap(t) }
    }

    /** 假仪表现在显示的（B5 调试卡片用）：导航、通知、日夜、天气、音乐、来电的最后一条，收到的图片栏 */
    fun shown(): List<Pair<String, String>> {
        val g = gate ?: return emptyList()
        return listOf("导航" to g.navLast, "通知" to g.note, "日夜" to g.night, "天气" to g.weather, "音乐" to g.music, "来电" to g.call,
            "图片栏" to g.images.filterValues { it != null }.entries.sortedBy { it.key }.joinToString(" ") { "${it.key}:${it.value!!.first}×${it.value!!.second}" }.ifEmpty { null },
            "大块数据" to g.bulkDone.entries.joinToString(" ") { "type ${it.key} #${it.value}" }.ifEmpty { null })
            .map { (k, v) -> k to (v ?: "--") }
    }

    /**
     * 假仪表附近的传感器（S6 扫描列表用）。多放一个心率带，验「只连绑定的那个」（B3 验收 3 的模拟版）。
     * MAC 是本地管理地址段（第一字节 0x02），不会和真设备撞
     */
    private val FAKE = listOf(
        FoundSensor(SensorKind.CSC, "02:5A:00:00:C5:01", "Wahoo CADENCE 0004", -58),
        FoundSensor(SensorKind.HR, "02:5A:00:00:48:01", "HRM-Dual:000001", -62),
        FoundSensor(SensorKind.HR, "02:5A:00:00:48:02", "Polar H10 000002", -80),
        FoundSensor(SensorKind.PWR, "02:5A:00:00:B0:01", "ASSIOMA 00003", -66),
    )
    fun fakeSensors(): List<FoundSensor> = FAKE

    private class FakeTransport(private val port: GatePort, dispatcher: CoroutineDispatcher, private val gate: FakeGate) : GateTransport {
        private val scope = CoroutineScope(SupervisorJob() + dispatcher)
        private var up = false

        init {
            // 仪表回包走 BLE 通知，大约 100 ms 后到
            gate.onNotify = { t -> scope.launch { delay(REPLY_MS); if (up) port.onNotify(t) } }
        }

        override fun start() {
            scope.launch {
                port.onTransport(TransportEvent.CONNECTING)
                delay(CONNECT_MS)
                up = true
                port.onTransport(TransportEvent.SUBSCRIBED)
                gate.subscribed()
            }
            // 假行程：车速跟手机推来的 #v；绑了的传感器给出踏频、心率、功率、轮速（像仪表 1 Hz 发 G,LR、D,）
            scope.launch {
                var k = 0
                while (isActive) {
                    delay(1_000); k++
                    val r = gate.ride
                    val csc = gate.bound["csc"]?.let { it in gate.sensorsNearby } == true
                    val hr = gate.bound["hr"]?.let { it in gate.sensorsNearby } == true
                    val pwr = gate.bound["pwr"]?.let { it in gate.sensorsNearby } == true
                    val v = gate.phoneKmh
                    val moving = (v ?: 0.0) > 1.0
                    r.kmh = v ?: 0.0
                    r.src = when { csc -> 2; v != null -> 1; else -> 0 }
                    // 手机推来的坡度 ≥ 4 %（#CG）时像在爬坡：踏频掉到 70 上下（骑行模型会建议换轻）、功率升高
                    val climbing = gate.lastGrade?.split(',')?.getOrNull(1)?.toIntOrNull()?.let { it >= 40 } == true
                    r.cad = if (csc) (if (moving) (if (climbing) 70 else 82) + (6 * sin(k / 7.0)).roundToInt() else 0) else null
                    r.hr = if (hr) 128 + (if (climbing) 20 else 0) + (18 * sin(k / 40.0)).roundToInt() + (k % 3) else null
                    r.power = if (pwr) (if (moving) (if (climbing) 270 else 205) + (45 * sin(k / 11.0)).roundToInt() else 0) else null
                    r.balance = if (pwr && moving) 48 + k % 4 else null
                    if (csc && r.wheelM == null) r.wheelM = 0.0
                    if (!csc) r.wheelM = null
                    gate.tick(1_000)
                }
            }
        }

        override fun stop() {
            up = false
            gate.disconnected()
            scope.cancel()
        }

        override fun kick() {
            scope.launch {
                while (up) {
                    val b = port.nextWrite() ?: break
                    delay(WRITE_MS)
                    gate.receiveBytes(b)
                }
            }
        }
    }

    private const val CONNECT_MS = 800L
    private const val REPLY_MS = 120L
    private const val WRITE_MS = 15L
}
