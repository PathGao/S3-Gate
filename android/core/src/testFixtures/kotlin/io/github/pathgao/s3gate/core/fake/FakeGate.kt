package io.github.pathgao.s3gate.core.fake

import io.github.pathgao.s3gate.core.gate.proto.GateSettings
import io.github.pathgao.s3gate.core.gate.proto.Mode

/**
 * 假仪表：内存里按协议做仪表那一半（设计文档第 7 节「假仪表」）。模拟器没有蓝牙，单测和 debug 包都用它。
 * 同步、无线程：收到一条命令就立即把回包交给 [onNotify]；延迟由调用方（debug 包的假传输层）加。
 *
 * 行为对照固件 main/ble.c、main/s3ext.c、main/s3link.c、main/app.c：
 * - 订阅后发一次 `U,1`，再发一条电量 `V,`（`V,` 是原协议通知，不需要 `#SH`）
 * - `#SH` 后回 `G,H`，之后才回 `G,` 开头的通知；[legacy] 时装作不认扩展的老固件，不回
 * - `#SM` 切模式并回 `G,M`；[ignoreMode] 时装作没收到（测超时）
 * - `#SD` 合法（序号在表内、不是侧页）就换表盘；不管合不合法都回 `G,D`（当前值）
 * - `#SP` 合法（表盘有配色、配色在范围内）就换；回 `G,P`（当前值，没有配色的表盘回 0）。`#SP?` 回全部有配色的表盘，最后 `G,PE`
 * - `#SK` 按 [GateSettings] 校验，合法就存；不管合不合法都回 `G,K`（当前值）。`#SK?` 回全部键，最后 `G,KE`
 * - `#TM` 记下对时
 * - `#SB,类,MAC` 绑定（csc/hr/pwr 记下 MAC，回 `G,B` 状态 1 搜索中；[sensorsNearby] 里有这个 MAC 时再回 2 已连）；
 *   `#SB,类` 解绑回 `G,B,类,,0`；obd/bms/tpms 这一版不连，回状态 0。`#SB?` 回三类，最后 `G,BE`
 * - `#SU` 记下订阅掩码；[tick] 每秒按掩码发 `G,LR`（来自 [ride]）、`D,`（有轮速传感器时）
 * - `#SR,1` 行程清零并回 `G,R,1`；`#SG`、`#CG`、`#CS`、`#CP` 记下最后一条，`#CC` 清掉后两者
 * - 订阅位 3：[tick] 每秒在自行车模式发 `G,LM`（简化的骑行模型：W'bal 按 CP/W' 积分、目标带 = 基准功率 ±5 %、
 *   踏频 < 75 建议换轻、> 100 建议换重，档位取齿比里的第一个牙盘和中间的飞轮）
 * - `#SL` 表盘列表（能力位 18）：分片拼齐后清洗（不认识的、重复的去掉，一个主表盘都没有 = 默认），当前表盘不在列表里换成第一个主表盘并回 `G,D`；
 *   回 `G,DL`。`#SL?` 回三个模式，最后 `G,DLE`。`#SD` 不在列表里的表盘不换。默认列表 = [defaultLists]（没给时全部表盘）
 * - 仪表菜单里点中间大图提交：[commitFromMenu] 回 `G,M`（模式变了才发）和 `G,D`；点配色条：[tapPalette] 回 `G,P`
 * - B5：[receiveBytes] 收 'B' 图片（记下每栏最后一张的宽高）和 'M' 大块数据（收齐回 `K,类型,编号`）；
 *   `#SN` `#n` `#W` `#WX` `#Z` `#i` 和导航命令记下最后一条（[navLast]、[note]…）；[userTap] 模拟仪表上的 `T,` 操作
 */
private val MAC = Regex("^[0-9A-F]{2}(:[0-9A-F]{2}){5}$")

class FakeGate(
    var mode: Mode = Mode.MOTO,
    var legacy: Boolean = false,
    var ignoreMode: Boolean = false,
    var batteryPercent: Int = 76,
    val firmware: String = "0.4.0-fake",
    val name: String = "S3-Gate-FA4E",
    /** 三个模式各有多少个表盘 */
    val dialCounts: List<Int> = listOf(15, 8, 62),
    /** 有配色的表盘：(模式, 序号) → 配色套数。默认取固件里的几个 */
    val paletteCounts: Map<Pair<Int, Int>, Int> = mapOf((0 to 10) to 11, (1 to 0) to 2, (1 to 2) to 2, (2 to 0) to 2, (2 to 1) to 2),
    /** 侧页（天气、音乐），不能用 #SD 选 */
    val sidePages: Set<Pair<Int, Int>> = setOf(0 to 1, 0 to 14),
    /** 三个模式的默认表盘列表（固件：左右滑的圈去掉 Beta）；null = 每个模式全部表盘按序号 */
    val defaultLists: List<List<Int>>? = null,
) {
    var onNotify: (String) -> Unit = {}

    /** 收到的全部命令，按顺序 */
    val received = mutableListOf<String>()
    /** 最近一次 #TM：UTC 秒、时区分钟 */
    var clock: Pair<Long, Int>? = null; private set
    /** 本连接收过 #SH */
    var ext = false; private set

    val dials = mutableListOf(0, 0, 0)
    /** 各表盘当前配色（没有的是 0） */
    val palettes = mutableMapOf<Pair<Int, Int>, Int>()
    /** 设置的真值，键顺序同固件 s3ext.h 的 s3_key_t（#SK? 按这个顺序回） */
    val settings = linkedMapOf(
        "br" to "80", "vol" to "60", "slp" to "120", "un" to "0", "nig" to "0", "whl" to "2105", "hrm" to "0", "ftp" to "0",
        "cp" to "0", "wp" to "0", "fit" to "0", "kg" to "700", "bkg" to "90", "cda" to "320", "crr" to "50", "base" to "0",
        "tank" to "0", "fuel" to "0", "al_cool" to "0", "al_volt" to "0", "al_rpm" to "0", "sh_up" to "0", "sh_dn" to "0",
        "ctmp" to "0", "l100" to "0", "brn" to "30", "dt" to "", "gr" to "",
    )
    /**
     * 能力位：这一版固件实现了设置、配色、传感器绑定、实时订阅、通知、骑行模型、爬坡、全彩地图、全彩帧 4 位类别（main/s3ext.h S3_CAPS）。
     * [classFrames] 为 false 时装作上一版固件（没有位 15，手机发 fmt 1）
     */
    val caps get() = (1 shl 0) or (1 shl 1) or (1 shl 2) or (1 shl 3) or (1 shl 5) or (1 shl 6) or (1 shl 7) or (1 shl 14) or
        (if (classFrames) 1 shl 15 else 0) or (if (dialListCap) 1 shl 18 else 0) or (if (ghostCap) 1 shl 19 else 0)
    var classFrames = true
    /** false = 装作没有表盘列表的旧固件（不报能力位 18、不认 #SL） */
    var dialListCap = true
    /** 原路线 type 4（能力位 19），App 也拿它判断仪表认不认 `#Q`、`#w`（Caps.MAP_TOGGLES） */
    var ghostCap = true

    /** 用户定的表盘列表（清洗过）；没有 = 用默认 */
    val userLists = mutableMapOf<Int, List<Int>>()
    private val listRx = mutableMapOf<Int, MutableList<Int>>()
    private fun defaultList(m: Int) = defaultLists?.getOrNull(m) ?: (0 until dialCounts[m]).toList()
    /** 模式 m 现在生效的列表 */
    fun shownList(m: Int) = userLists[m] ?: defaultList(m)
    private fun isMain(m: Int, d: Int) = d in 0 until dialCounts[m] && (m to d) !in sidePages
    private fun reportList(m: Int) {
        val l = shownList(m)
        val c = if (m in userLists) 1 else 0
        l.chunked(32).forEachIndexed { i, part -> onNotify("G,DL,$m,$c,${l.size},${i * 32},${part.joinToString("") { "%02x".format(it) }}") }
    }
    private fun setList(m: Int, raw: List<Int>?) {
        val ok = defaultList(m).toSet() + (0 until dialCounts[m]).filter { isMain(m, it) }
        val clean = raw?.filter { it in ok }?.distinct()?.takeIf { l -> l.any { isMain(m, it) } }
        if (clean == null) userLists.remove(m) else userLists[m] = clean
        if (dials[m] !in shownList(m)) {
            dials[m] = shownList(m).first { isMain(m, it) }
            if (ext) onNotify("G,D,$m,${dials[m]}")
        }
        if (ext) reportList(m)
    }

    init {   // 固件开机：存的表盘不在列表里就用列表里第一个主表盘
        for (m in 0..2) if (dials[m] !in shownList(m)) dials[m] = shownList(m).firstOrNull { isMain(m, it) } ?: 0
    }

    // ---- B5 ----
    /** 每栏最后一张图：宽 × 高（清空是 null） */
    val images = mutableMapOf<Int, Pair<Int, Int>?>()
    private val bulkGot = mutableMapOf<Int, Triple<Int, Int, MutableSet<Int>>>()
    /** 收齐的大块数据：类型 → 最后一份的编号 */
    val bulkDone = mutableMapOf<Int, Int>()
    /** 最后一条导航命令（方向距离、A,0、C） */
    var navLast: String? = null; private set
    var note: String? = null; private set
    var night: String? = null; private set
    var weather: String? = null; private set
    var music: String? = null; private set
    var call: String? = null; private set

    /** 二进制包（'B' 'M'）；文字走 [receive] */
    fun receiveBytes(b: ByteArray) {
        if (b.isEmpty()) return
        when (b[0].toInt().toChar()) {
            'B' -> if (b.size >= 10) {
                val slot = b[1].toInt() and 0xFF
                val w = (b[5].toInt() and 0xFF) or (b[6].toInt() and 0xFF shl 8); val h = b[7].toInt() and 0xFF
                if (slot < 16) images[slot] = if (w == 0 || h == 0) null else w to h
            }
            'M' -> if (b.size >= 15) {
                val type = b[1].toInt() and 0xFF; val id = b[2].toInt() and 0xFF
                val parts = (b[3].toInt() and 0xFF) or (b[4].toInt() and 0xFF shl 8)
                val seq = (b[5].toInt() and 0xFF) or (b[6].toInt() and 0xFF shl 8)
                val cur = bulkGot[type]?.takeIf { it.first == id && it.second == parts } ?: Triple(id, parts, mutableSetOf<Int>()).also { bulkGot[type] = it }
                cur.third += seq
                if (cur.third.size == parts && ext) { bulkDone[type] = id; onNotify("K,$type,$id") }
            }
            else -> receive(String(b, Charsets.UTF_8))
        }
    }

    /** 仪表上的操作：`T,A` 来电按住接听、`T,W` 要天气、`T,M,Q` 进音乐页、`T,M,T,0,0,1` 播放暂停… */
    fun userTap(t: String) { onNotify(t) }

    /** 三类传感器绑定的 MAC（csc、hr、pwr），null = 没绑定 */
    val bound = linkedMapOf<String, String?>("csc" to null, "hr" to null, "pwr" to null)
    /** 「附近开着的传感器」：绑定了这些 MAC 就立刻算连上 */
    val sensorsNearby = mutableSetOf<String>()
    /** 当前订阅掩码（#SU），断开清零 */
    var subMask = 0; private set
    /** 最后一条 #SG、#CG */
    var lastGps: String? = null; private set
    var lastGrade: String? = null; private set
    var lastClimb: String? = null; private set
    var lastProfile: String? = null; private set
    /** 收到 #CC 的次数 */
    var climbClears = 0; private set
    private var wbal: Double? = null

    /** 假行程：仪表的车速、里程、时长和传感器读数，[tick] 推进 */
    data class Ride(
        var kmh: Double = 0.0, var src: Int = 0, var distM: Double = 0.0, var rideS: Int = 0, var maxKmh: Double = 0.0,
        var cad: Int? = null, var hr: Int? = null, var power: Int? = null, var balance: Int? = null, var wheelM: Double? = null,
    )
    val ride = Ride()
    /** 手机推来的车速（#v、#p 的最后一项）；假行程拿它当车速 */
    var phoneKmh: Double? = null; private set
    /** 毫秒时钟（仪表 esp_timer），[tick] 推进 */
    var clockMs = 0L; private set

    /** 手机订阅了 TX */
    fun subscribed() {
        ext = false
        onNotify("U,1")
        onNotify("V,$batteryPercent,0,0,3950")
    }

    fun disconnected() { ext = false; subMask = 0 }

    fun receive(text: String) {
        val t = text.trim()
        received += t
        val f = t.split(',')
        when {
            t.startsWith("#SH,") -> if (!legacy) {
                ext = true
                onNotify("G,H,1,$firmware,${mode.code},${dials[0]},${dials[1]},${dials[2]},${Integer.toHexString(caps)},${dialCounts.joinToString("/")}")
            }
            t.startsWith("#SM,") && f.size == 2 -> {
                if (legacy || ignoreMode) return
                Mode.of(f[1].toIntOrNull() ?: return)?.let { switchMode(it) }
            }
            t.startsWith("#SD,") && f.size == 3 -> {
                val m = f[1].toIntOrNull()?.takeIf { it in 0..2 } ?: return
                val d = f[2].toIntOrNull()?.takeIf { it in 0..99 } ?: return
                if (d < dialCounts[m] && (m to d) !in sidePages && (!dialListCap || d in shownList(m))) dials[m] = d
                if (ext) onNotify("G,D,$m,${dials[m]}")
            }
            t == "#SP?" -> if (ext) {
                paletteCounts.keys.sortedWith(compareBy({ it.first }, { it.second })).forEach { onNotify("G,P,${it.first},${it.second},${palettes[it] ?: 0}") }
                onNotify("G,PE")
            }
            t.startsWith("#SP,") && f.size == 4 -> {
                val m = f[1].toIntOrNull()?.takeIf { it in 0..2 } ?: return
                val d = f[2].toIntOrNull()?.takeIf { it in 0..99 } ?: return
                val p = f[3].toIntOrNull()?.takeIf { it in 0..99 } ?: return
                val n = paletteCounts[m to d] ?: 0
                if (n >= 2 && p < n) palettes[m to d] = p
                if (ext) onNotify("G,P,$m,$d,${palettes[m to d] ?: 0}")
            }
            t == "#SL?" -> if (ext && dialListCap) {
                (0..2).forEach { reportList(it) }
                onNotify("G,DLE")
            }
            t.startsWith("#SL,") && dialListCap && ext -> {
                val m = f.getOrNull(1)?.toIntOrNull()?.takeIf { it in 0..2 } ?: return
                if (f.size == 3 && f[2] == "0") { listRx.remove(m); setList(m, null); return }
                if (f.size != 5) return
                val total = f[2].toIntOrNull() ?: return
                val off = f[3].toIntOrNull() ?: return
                val items = f[4].chunked(2).map { it.toIntOrNull(16) ?: return }
                val cur = if (off == 0) mutableListOf<Int>().also { listRx[m] = it } else listRx[m]
                if (cur == null || cur.size != off) { listRx.remove(m); reportList(m); return }
                cur += items
                if (cur.size >= total) { listRx.remove(m); setList(m, cur.take(total)) }
            }
            t == "#SK?" -> if (ext) {
                settings.forEach { (k, v) -> onNotify("G,K,$k,$v") }
                onNotify("G,KE")
            }
            t.startsWith("#SK,") && f.size == 3 -> {
                val k = f[1]
                if (k !in settings) return   // 不认识的键静默忽略
                if (GateSettings.of(k)?.valid(f[2]) == true) settings[k] = f[2]
                if (ext) onNotify("G,K,$k,${settings[k]}")
            }
            t == "#SB?" -> if (ext) {
                bound.keys.forEach { reportBind(it) }
                onNotify("G,BE")
            }
            t.startsWith("#SB,") && f.size in 2..4 -> {
                val k = f[1]
                val mac = f.getOrNull(2)?.uppercase()
                if (mac != null && !MAC.matches(mac)) return
                if (k in bound) { bound[k] = mac; if (ext) reportBind(k) }
                else if (k in setOf("obd", "bms", "tpms") && ext) onNotify("G,B,$k,,0")
            }
            t.startsWith("#SU,") && f.size == 2 -> subMask = f[1].toIntOrNull()?.takeIf { it in 0..255 } ?: return
            t == "#SR,1" -> {
                ride.distM = 0.0; ride.rideS = 0; ride.maxKmh = 0.0
                if (ext) onNotify("G,R,1")
            }
            t.startsWith("#SG,") -> lastGps = t
            t.startsWith("#CG,") -> lastGrade = t
            t.startsWith("#CS,") -> lastClimb = t
            t.startsWith("#CP,") -> lastProfile = t
            t == "#CC" -> { lastClimb = null; lastProfile = null; climbClears++ }
            t.startsWith("#SN,") -> note = t
            t.startsWith("#n,") -> night = t
            t.startsWith("#W,") -> weather = t
            t.startsWith("#Z,") -> music = t
            t.startsWith("#i,") -> call = t
            t == "A,0" || t == "C" || Regex("^(L|R|SL|SR|U|S),\\d+(,-?\\d+)?$").matches(t) -> navLast = t
            t.startsWith("#v,") && f.size == 2 -> f[1].toIntOrNull()?.let { phoneKmh = it.toDouble() }
            t.startsWith("#p,") && f.size == 6 -> f[5].toIntOrNull()?.let { phoneKmh = it.toDouble() }
            t.startsWith("#TM,") && f.size == 3 -> {
                val s = f[1].toLongOrNull(); val tz = f[2].toIntOrNull()
                if (s != null && tz != null && tz in -840..840) clock = s to tz
            }
        }
    }

    /** 收到 #SM 后切换，回报 G,M */
    fun switchMode(m: Mode) {
        mode = m
        if (ext) onNotify("G,M,${m.code}")
    }

    /**
     * 仪表菜单里点中间大图提交（docs/operation-logic.md 第 10 节）：模式变了先发 G,M，再发 G,D。
     * 选的是侧页或越界时什么都不做（固件菜单里本来就选不到）
     */
    fun commitFromMenu(m: Mode, dial: Int) {
        if (dial !in 0 until dialCounts[m.code] || (m.code to dial) in sidePages) return
        dials[m.code] = dial
        if (mode != m) switchMode(m)
        if (ext) onNotify("G,D,${m.code},$dial")
    }

    /** 传感器开机或走远：附近有没有这个 MAC，绑定了的回报连接状态 */
    fun sensorPresence(mac: String, near: Boolean) {
        val m = mac.uppercase()
        if (near) sensorsNearby += m else sensorsNearby -= m
        bound.filterValues { it == m }.keys.forEach { if (ext) reportBind(it, lostIfAbsent = true) }
    }

    /** 过了 [ms] 毫秒：推进假行程，到整秒按订阅发 G,LR 和 D, */
    fun tick(ms: Long) {
        val before = clockMs / 1000
        clockMs += ms
        val dt = ms / 1000.0
        if (ride.kmh > 0.5) { ride.distM += ride.kmh / 3.6 * dt; ride.wheelM = ride.wheelM?.plus(ride.kmh / 3.6 * dt) }
        if (ride.kmh > ride.maxKmh) ride.maxKmh = ride.kmh
        if (clockMs / 1000 == before) return
        if (ride.kmh > 1.0) ride.rideS++
        if (!ext) return
        if (subMask and 1 != 0) {
            fun o(v: Int?) = v ?: -1
            val kmh = if (ride.src == 0) -1 else Math.round(ride.kmh * 10).toInt()
            onNotify("G,LR,$clockMs,$kmh,${ride.src},${ride.distM.toInt()},${ride.rideS},${Math.round(ride.maxKmh * 10)}," +
                "${o(ride.cad)},${o(ride.hr)},${o(ride.power)},${o(ride.balance)}")
        }
        ride.wheelM?.let { if (mode == Mode.BIKE) onNotify("D,${it.toInt()}") }
        if (subMask and 8 != 0 && mode == Mode.BIKE) onNotify(model())
    }

    /** 简化的骑行模型，一秒一条 G,LM（只给 App 记录、界面用，算法不照固件） */
    private fun model(): String {
        val cp = settings["cp"]!!.toInt(); val wp = settings["wp"]!!.toInt()
        val p = ride.power
        val w = if (cp > 0 && wp > 0 && p != null) {
            val cur = wbal ?: wp.toDouble()
            (if (p > cp) cur - (p - cp) else cur + (cp - p) * (wp - cur) / wp).coerceIn(0.0, wp.toDouble()).also { wbal = it }
        } else null
        val base = settings["base"]!!.toInt().takeIf { it > 0 } ?: (cp * 3 / 4).takeIf { it > 0 }
        val est = if (p == null && ride.kmh > 1) Math.round(ride.kmh * ride.kmh / 3.0).toInt() else null
        val pw = p ?: est
        val zone = if (pw != null && cp > 0) (1 + listOf(55, 75, 90, 105, 120, 150).count { pw * 100 / cp >= it }) else null
        val cad = ride.cad
        val dir = when { cad == null || cad == 0 -> 0; cad < 75 -> 2; cad > 100 -> 1; else -> 0 }
        val dt = settings["dt"]!!.split(':').takeIf { it.size == 2 }
        val front = dt?.get(0)?.split('/')?.last()?.toIntOrNull()
        val rear = dt?.get(1)?.split('/')?.let { it[it.size / 2].toIntOrNull() }
        fun o(v: Int?) = v ?: -1
        val lo = base?.let { it * 95 / 100 }; val hi = base?.let { it * 105 / 100 }
        return "G,LM,$clockMs,${o(w?.toInt())},${o(zone)},${o(lo)},${o(hi)},$dir,${o(front)},${o(rear)},${if (dir != 0 && cad != null) 88 else -1},${o(est)}"
    }

    private fun reportBind(k: String, lostIfAbsent: Boolean = false) {
        val mac = bound[k]
        val st = when {
            mac == null -> 0
            mac in sensorsNearby -> 2
            lostIfAbsent -> 3
            else -> 1
        }
        onNotify("G,B,$k,${mac ?: ""},$st")
    }

    /** 仪表上点配色条换配色：回报 G,P */
    fun tapPalette(m: Int, d: Int) {
        val n = paletteCounts[m to d] ?: return
        val p = ((palettes[m to d] ?: 0) + 1) % n
        palettes[m to d] = p
        if (ext) onNotify("G,P,$m,$d,$p")
    }
}
