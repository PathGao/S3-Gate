package io.github.pathgao.s3gate.core.gate.proto

/** 仪表的三种模式。[code] 是协议里的数字（docs/phone-app-design.md 6.3 `#SM`） */
enum class Mode(val code: Int, val label: String) {
    MOTO(0, "摩托"), BIKE(1, "自行车"), CAR(2, "汽车");

    companion object {
        fun of(code: Int): Mode? = entries.firstOrNull { it.code == code }
    }
}

/** 仪表 → 手机的一条通知，解析后（MotoNav 协议第 3 节 + 设计文档 6.4） */
sealed interface GateIn {
    /** `U,1`：订阅后仪表发一次（MotoNav 原版认证后发三次） */
    data object Verified : GateIn

    /** `K,类型,编号`：一份 'M' 大块数据收齐 */
    data class BulkAck(val type: Int, val id: Int) : GateIn

    /**
     * `G,MN,类型,编号,总片数,缺的片…`：一份 'M' 收到一部分、缺这些片（能力位 17，协议 2.15「缺片回报」）。
     * 缺的片写成 `a` 或 `a-b`，[seqs] 是展开后的片序号（从小到大）。只补这些片；8 秒整份重发照旧兜底
     */
    data class BulkMissing(val type: Int, val id: Int, val parts: Int, val seqs: List<Int>) : GateIn

    /** `V,电量,充电,USB,mV`。电量 -1 = 没有电池，存成 null；mV 同理 */
    data class Battery(val percent: Int?, val charging: Boolean, val usb: Boolean, val millivolts: Int?) : GateIn

    /** `G,H,协议版本,固件版本,模式,摩托表盘,自行车表盘,汽车表盘,caps(十六进制),a/b/c` */
    data class Hello(
        val proto: Int,
        val firmware: String,
        val mode: Mode,
        /** 三个模式当前表盘序号，按 [Mode] 顺序 */
        val dials: List<Int>,
        val caps: Int,
        /** 三个模式各有多少个表盘 */
        val dialCounts: List<Int>,
    ) : GateIn {
        fun has(cap: Int) = caps and (1 shl cap) != 0
    }

    /** `G,M,模式` */
    data class ModeIs(val mode: Mode) : GateIn

    /** `G,D,模式,序号` */
    data class DialIs(val mode: Mode, val index: Int) : GateIn

    /** `G,P,模式,序号,配色`：这个表盘现在用第几套配色（#SP 的回报、仪表上点按换配色、#SP? 的回答） */
    data class PaletteIs(val mode: Mode, val index: Int, val palette: Int) : GateIn

    /**
     * `G,MS,样式号,x,y,w,h,圆半径,车x,车y,米每像素x100,街区,道路,绿地,水面,图外,路线,描边,走过,路线宽,描边宽,走过宽,标志`：
     * 仪表当前地图表盘的样式（固件 uk_map_style_t，颜色 0xRRGGBB；标志 bit0 画走过的路线、bit1 画终点）。手机照它出全彩帧（'M' 5），
     * 帧头带上 [tok]。`G,MS,0` = 现在不是地图表盘，[tok] 为 0、其余字段无意义
     */
    data class MapStyle(
        val tok: Int, val x: Int = 0, val y: Int = 0, val w: Int = 0, val h: Int = 0, val clipR: Int = 0, val carX: Int = 0, val carY: Int = 0,
        val mPxX100: Int = 0, val cols: List<Int> = emptyList(), val off: Int = 0, val route: Int = 0, val edge: Int = 0, val passed: Int = 0,
        val routeW: Int = 0, val edgeW: Int = 0, val passedW: Int = 0, val flags: Int = 0,
    ) : GateIn {
        val showPassed get() = flags and 1 != 0
        val dest get() = flags and 2 != 0
    }

    /** `G,PE`：#SP? 的回答结束 */
    data object PalettesEnd : GateIn

    /**
     * `G,DL,模式,自定,总数,起点,十六进制`：这个模式仪表上显示哪些表盘、按什么顺序（能力位 18）的一片，最多 32 个。
     * [custom] false = 默认列表（用户没定过，正式表盘全显示、Beta 不显示）。拼齐见 [DialListRx]
     */
    data class DialListPart(val mode: Mode, val custom: Boolean, val total: Int, val off: Int, val items: List<Int>) : GateIn

    /** `G,DLE`：`#SL?` 的 G,DL 发完 */
    data object DialListsEnd : GateIn

    /**
     * `G,MR`：仪表要四色底图（'M' 3）。仪表在全彩帧（fmt 2）连续能用时把四色底图放掉省内存，全彩帧不能用了（回退）才要回来。
     * 手机马上重发最近那张（能力位 15，协议 2.15「全彩帧的类别」、A4）
     */
    data object MapWanted : GateIn

    /** `G,K,键,值`：设置的当前值（#SK 的回报，不合法时也回，值是仪表上的真值；#SK? 的回答）。值原样，齿比是字符串 */
    data class SettingIs(val key: String, val value: String) : GateIn

    /** `G,KE`：#SK? 的回答结束 */
    data object SettingsEnd : GateIn

    /** `G,B,类,MAC,状态`：传感器绑定和连接状态（#SB 的回报、连接变化、#SB? 的回答）。没绑定时 [mac] 是 null */
    data class Bind(val kind: SensorKind, val mac: String?, val state: BindState) : GateIn

    /** `G,BE`：#SB? 的回答结束 */
    data object BindsEnd : GateIn

    /** `G,R,项`：计数器清零完成 */
    data class ResetDone(val item: Int) : GateIn

    /**
     * `G,LR,t_ms,车速x10,来源,里程m,时长s,最高x10,踏频,心率,功率,平衡`：1 Hz 实时数据（订阅位 0）。无值的字段是 null。
     * [src]：0 没有 1 手机 2 速度传感器 3 OBD（固件 speed_src_t）
     */
    data class Live(
        val tMs: Long, val kmhX10: Int?, val src: Int, val distM: Int, val rideS: Int, val maxX10: Int,
        val cadence: Int?, val hr: Int?, val power: Int?, val balance: Int?,
    ) : GateIn

    /** `G,LM,t_ms,W'bal J,区间,目标下限,目标上限,方向,前,后,目标踏频,估算功率`：骑行模型（订阅位 3） */
    data class LiveModel(
        val tMs: Long, val wbalJ: Int?, val zone: Int?, val tgtLo: Int?, val tgtHi: Int?, val shiftDir: Int,
        val front: Int?, val rear: Int?, val tgtCad: Int?, val estPower: Int?,
    ) : GateIn

    /** `G,LG,t_ms,倾角x10,横向g x100,纵向g x100`：10 Hz（订阅位 2） */
    data class LiveG(val tMs: Long, val leanX10: Int?, val latX100: Int?, val lonX100: Int?) : GateIn

    /** `D,累计米`：轮速传感器累计里程（开机起） */
    data class Wheel(val meters: Int) : GateIn

    /** `T,A`：来电页按住 0.2 秒，请求接听（协议第 3 节） */
    data object AnswerCall : GateIn

    /** `T,W`：仪表天气页要天气 */
    data object WeatherWanted : GateIn

    /** `T,M,Q`：进了音乐页，要音乐状态 */
    data object MusicQuery : GateIn

    /** `T,M,P/T/N,x,y,按钮`：上一首 / 播放暂停 / 下一首 */
    data class MusicKey(val key: Char) : GateIn

    /** 不认识或格式不对的通知，原样留给协议日志 */
    data class Other(val text: String) : GateIn
}

/** `#CS` 的各项（docs/free-climb.md 第 6 节），不知道的是 -1 */
data class ClimbStatus(
    val state: Int, val pid: Int, val idx: Int, val cnt: Int, val lenM: Int, val avgX10: Int,
    val doneM: Int, val leftM: Int, val ascLeftM: Int, val leftAvgX10: Int, val toStartM: Int,
)

/** `#SB` / `G,B` 的传感器类（设计文档 6.3），[code] 是协议里的名字 */
enum class SensorKind(val code: String, val label: String) {
    CSC("csc", "速度踏频"), HR("hr", "心率"), PWR("pwr", "功率"), OBD("obd", "OBD"), BMS("bms", "BMS"), TPMS("tpms", "胎压");

    companion object {
        fun of(code: String): SensorKind? = entries.firstOrNull { it.code == code }
        /** 这一版仪表会去连的三类 */
        val LIVE = listOf(CSC, HR, PWR)
    }
}

/** `G,B` 的状态：0 未绑定 1 搜索中 2 已连 3 丢失 */
enum class BindState(val code: Int, val label: String) {
    NONE(0, "未绑定"), SEARCHING(1, "搜索中"), CONNECTED(2, "已连"), LOST(3, "丢失");

    companion object {
        fun of(code: Int): BindState? = entries.firstOrNull { it.code == code }
    }
}

/** `#SU` 订阅位（设计文档 6.3） */
object Sub {
    const val LR = 1
    const val LO = 2
    const val LG = 4
    const val LM = 8
    const val LB = 16
}

/** 能力位（设计文档 6.2） */
object Caps {
    const val SETTINGS = 0
    const val PALETTE = 1
    const val SENSOR_BIND = 2
    const val SUBSCRIBE = 3
    const val OBD = 4
    const val NOTIFY = 5
    const val MODEL = 6
    const val CLIMB = 7
    const val MAP = 8
    const val WORKOUT = 9
    const val SEGMENT = 10
    const val BMS = 11
    const val TPMS = 12
    const val OTA = 13
    const val MAP_FC = 14
    /** 全彩帧 fmt 2（4 位语义类别，表盘自带调色板）和 `G,MR`（仪表要四色底图） */
    const val MAP_CLS = 15
    /** 音乐频谱 `#SV`（协议 2.18）：仪表的 car_waveclock、car_wave 条条跟着手机放的音乐跳 */
    const val SPECTRUM = 16
    /** 'M' 缺片回报 `G,MN`（协议 2.15）：仪表一份没收齐时马上说缺哪些，App 只补这些 */
    const val BULK_MISS = 17
    /** 表盘列表 `#SL` `#SL?` `G,DL`：App 定仪表上显示哪些表盘、按什么顺序 */
    const val DIAL_LIST = 18
    /** 'M' type 4 原路线 + `#o`（G16）：仪表把导入的分享路线画成淡色细线 */
    const val GHOST = 19
    /**
     * 弯急上色 `#Q`、清爽模式 `#w`（G8、G14）：固件没给单独的能力位。它们和原路线（位 19）是同一批（2026-12-08）进的固件，
     * App 拿位 19 当「这台仪表认 `#Q`、`#w`」的判据（协议第 4 节）
     */
    const val MAP_TOGGLES = GHOST
    /** 全彩帧 fmt 3（8 位混色下标 + 混色表）：边上的过渡像素保住抗锯齿，颜色仍由表盘定 */
    const val MAP_MIX = 20

    /** 界面上显示的名字 */
    val NAMES = mapOf(
        SETTINGS to "设置", PALETTE to "配色", SENSOR_BIND to "传感器绑定", SUBSCRIBE to "实时数据", OBD to "OBD 透传", NOTIFY to "通知",
        MODEL to "骑行模型", CLIMB to "爬坡", MAP to "地图", MAP_FC to "全彩地图", MAP_CLS to "全彩地图 4 位", WORKOUT to "训练", SEGMENT to "赛段", BMS to "BMS", TPMS to "胎压", OTA to "OTA", SPECTRUM to "音乐频谱", BULK_MISS to "缺片回报", DIAL_LIST to "表盘列表", GHOST to "原路线", MAP_MIX to "全彩地图混色",
    )
}

/**
 * 手机 → 仪表的文字命令编码，和仪表 → 手机的通知解析。格式以设计文档第 6 节和 MotoNav 协议 2.17、第 3 节为准。
 * 到 B4：`#TM #SH #SM #SD #SP #SP? #SK #SK? #SB #SB? #SU #SR #SG #CG #CS #CP #CC #v #p`，
 * `U K V D G,H G,M G,D G,P G,PE G,K G,KE G,B G,BE G,R G,LR G,LM G,LG`。
 */
object GateCodec {
    /** 协议版本（`#SH` 第一项、`G,H` 第一项） */
    const val PROTO = 1

    /** `#TM,<UTC 秒>,<时区分钟>`。时区范围 −840..840，越界时仪表静默忽略，这里先挡住 */
    fun clock(utcSeconds: Long, tzMinutes: Int): String {
        require(tzMinutes in -840..840) { "时区偏移超出 ±14 小时：$tzMinutes" }
        return "#TM,$utcSeconds,$tzMinutes"
    }

    /** `#SH,<协议版本>,<App 版本>` */
    fun hello(appVersion: String): String {
        require(appVersion.isNotEmpty() && ',' !in appVersion) { "App 版本不能为空或带逗号" }
        return "#SH,$PROTO,$appVersion"
    }

    /** `#SM,<模式>` */
    fun mode(m: Mode) = "#SM,${m.code}"

    /** `#SD,<模式>,<表盘序号>`，序号 0..99（固件 s3ext.c） */
    fun dial(m: Mode, index: Int): String {
        require(index in 0..99) { "表盘序号越界：$index" }
        return "#SD,${m.code},$index"
    }

    /** `#SP,<模式>,<表盘序号>,<配色>`，都是 0..99 */
    fun palette(m: Mode, index: Int, palette: Int): String {
        require(index in 0..99 && palette in 0..99) { "表盘序号或配色越界：$index/$palette" }
        return "#SP,${m.code},$index,$palette"
    }

    /** `#SP?`：问全部有配色的表盘现在的配色（设计文档之外新加，回一串 G,P，最后 G,PE） */
    const val PALETTE_QUERY = "#SP?"

    /** `#SK,<键>,<值>`。键 1..7 个字符；值 1..63 个字符（齿比可为空串 = 清掉，固件也接受），都不能带逗号 */
    fun setting(key: String, value: String): String {
        require(key.length in 1..7 && ',' !in key) { "设置键不对：$key" }
        require(value.length <= 63 && ',' !in value && '|' !in value) { "设置值不对：$value" }
        return "#SK,$key,$value"
    }

    /** `#SK?`：拉全部设置，回一串 G,K，最后 G,KE */
    const val SETTINGS_QUERY = "#SK?"

    /** `#SB?`：问三类传感器的绑定和连接状态（设计文档之外新加，回 G,B…，最后 G,BE） */
    const val BIND_QUERY = "#SB?"

    private val MAC = Regex("^[0-9A-F]{2}(:[0-9A-F]{2}){5}$")

    /** `#SB,<类>,<MAC>[,<名字>]`：绑定。MAC 统一大写；名字只给手机自己看，去掉逗号和 |，截到 20 字 */
    fun bind(kind: SensorKind, mac: String, name: String? = null): String {
        val m = mac.uppercase()
        require(MAC.matches(m)) { "MAC 不对：$mac" }
        val n = name?.replace(Regex("[,|\\s]+"), "_")?.trim('_')?.take(20)?.takeIf { it.isNotEmpty() }
        return "#SB,${kind.code},$m" + (n?.let { ",$it" } ?: "")
    }

    /** `#SB,<类>`：解绑 */
    fun unbind(kind: SensorKind) = "#SB,${kind.code}"

    /** `#SU,<掩码>`：订阅实时数据，0 = 全停 */
    fun subscribe(mask: Int): String { require(mask in 0..0xFF); return "#SU,$mask" }

    /** `#SR,<项>`：1 = 行程计数器清零 */
    fun reset(item: Int = 1): String { require(item >= 1); return "#SR,$item" }

    /** `#SG,<海拔 dm>,<卫星数>,<hdop_x10>,<水平精度 m>,<累计爬升 m>`，无值写 -1 */
    fun gps(altDm: Int?, sats: Int?, hdopX10: Int?, accM: Int?, ascM: Int?): String =
        "#SG,${altDm ?: -1},${sats ?: -1},${hdopX10 ?: -1},${accM ?: -1},${ascM ?: -1}"

    /** `#CG,<坡度x10>,<质量>`：质量 0 没有 1 粗略（只有 GPS）2 好（气压计）；坡度 ±1000 */
    fun grade(x10: Int, quality: Int): String {
        require(x10 in -1000..1000 && quality in 0..2)
        return "#CG,$x10,$quality"
    }

    /**
     * `#CS,状态,剖面号,第N,共M,坡长m,均坡x10,已骑m,剩余m,剩余爬升m,剩余均坡x10,距起点m`（docs/free-climb.md 第 6 节）。
     * 状态 0 无 1 前方有坡 2 坡上 3 登顶；不知道的数填 -1（爬坡一期的剩余三项、共 M）
     */
    fun climb(st: ClimbStatus): String {
        require(st.state in 0..3)
        return listOf(st.state, st.pid, st.idx, st.cnt, st.lenM, st.avgX10, st.doneM, st.leftM, st.ascLeftM, st.leftAvgX10, st.toStartM)
            .joinToString(",", prefix = "#CS,")
    }

    /** 剖面最多 48 个点（仪表 S3_PROFILE_MAX） */
    const val PROFILE_MAX = 48

    /** `#CP,剖面号,点数,起点距离m,间距m,首点海拔dm,差1,差2,…`：等距海拔，首点绝对值，其余逐点差分（dm） */
    fun profile(pid: Int, startM: Int, stepM: Int, dm: List<Int>): String {
        require(dm.size in 2..PROFILE_MAX && stepM > 0 && startM >= 0)
        val sb = StringBuilder("#CP,$pid,${dm.size},$startM,$stepM,${dm[0]}")
        for (i in 1 until dm.size) sb.append(',').append(dm[i] - dm[i - 1])
        return sb.toString()
    }

    /** `#CC`：退出爬坡，仪表清掉爬坡状态和剖面 */
    const val CLIMB_CLEAR = "#CC"

    /** MotoNav 原命令 `#v,<km/h>`（协议 2.3） */
    fun speed(kmh: Int) = "#v,${kmh.coerceAtLeast(0)}"

    /** MotoNav 原命令 `#p,<坐标系>,<x 分米>,<y 分米>,<朝向>,<车速>`（协议 2.4） */
    fun position(frame: Int, xDm: Long, yDm: Long, heading: Int, kmh: Int) = "#p,$frame,$xDm,$yDm,$heading,${kmh.coerceAtLeast(0)}"

    fun parse(raw: String): GateIn {
        val t = raw.trim()
        val f = t.split(',')
        return runCatching {
            when {
                t == "U,1" -> GateIn.Verified
                f[0] == "K" && f.size == 3 -> GateIn.BulkAck(f[1].toInt(), f[2].toInt())
                f[0] == "V" && f.size == 5 -> GateIn.Battery(
                    f[1].toInt().takeIf { it >= 0 }?.also { require(it <= 100) }, bit(f[2]), bit(f[3]), f[4].toInt().takeIf { it >= 0 },
                )
                f[0] == "G" && f.size >= 2 -> parseG(f, t)
                f[0] == "T" && f.size >= 2 -> parseT(f)
                f[0] == "D" && f.size == 2 -> GateIn.Wheel(f[1].toInt().also { require(it >= 0) })
                else -> null
            }
        }.getOrNull() ?: GateIn.Other(t)
    }

    /** `T,…` 触摸类（协议第 3 节）：`T,P` 触摸坐标、`T,M,H` 没点中只记日志，当 Other */
    private fun parseT(f: List<String>): GateIn? = when {
        f[1] == "A" && f.size == 2 -> GateIn.AnswerCall
        f[1] == "W" && f.size == 2 -> GateIn.WeatherWanted
        f[1] == "M" && f.size == 3 && f[2] == "Q" -> GateIn.MusicQuery
        f[1] == "M" && f.size >= 3 && f[2].length == 1 && f[2][0] in "PTN" -> GateIn.MusicKey(f[2][0])
        else -> null
    }

    private fun bit(s: String) = when (s) { "0" -> false; "1" -> true; else -> error("不是 0/1：$s") }

    private fun parseG(f: List<String>, t: String): GateIn? = when (f[1]) {
        // 固件版本可能带逗号以外的任何字符；从两头取定长字段，中间剩下的都算固件版本
        "H" -> if (f.size < 10) null else {
            val tail = f.takeLast(6)
            val counts = tail[5].split('/').map { it.toInt() }
            require(counts.size == 3)
            GateIn.Hello(
                proto = f[2].toInt(),
                firmware = f.subList(3, f.size - 6).joinToString(","),
                mode = Mode.of(tail[0].toInt()) ?: error("模式越界"),
                dials = tail.subList(1, 4).map { it.toInt() },
                caps = tail[4].toInt(16),
                dialCounts = counts,
            )
        }
        "M" -> if (f.size == 3) Mode.of(f[2].toInt())?.let { GateIn.ModeIs(it) } else null
        "D" -> if (f.size == 4) Mode.of(f[2].toInt())?.let { GateIn.DialIs(it, f[3].toInt()) } else null
        "P" -> if (f.size == 5) Mode.of(f[2].toInt())?.let { GateIn.PaletteIs(it, f[3].toInt().also { require(it >= 0) }, f[4].toInt().also { require(it >= 0) }) } else null
        "PE" -> if (f.size == 2) GateIn.PalettesEnd else null
        "DL" -> if (f.size == 7) {
            val total = f[4].toInt().also { require(it in 1..DialListCodec.MAX) }
            val off = f[5].toInt().also { require(it in 0 until total) }
            val items = DialListCodec.unhex(f[6])
            require(items.isNotEmpty() && items.size <= DialListCodec.CHUNK && off + items.size <= total)
            Mode.of(f[2].toInt())?.let { GateIn.DialListPart(it, bit(f[3]), total, off, items) }
        } else null
        "DLE" -> if (f.size == 2) GateIn.DialListsEnd else null
        "MR" -> if (f.size == 2) GateIn.MapWanted else null
        "MN" -> if (f.size < 6) null else {
            val parts = f[4].toInt().also { require(it in 1..4096) }
            val seqs = f.drop(5).flatMap { r ->
                val ab = r.split('-')
                require(ab.size in 1..2)
                val a = ab[0].toInt(); val b = ab.last().toInt()
                require(a in 0..b && b < parts)
                (a..b).toList()
            }
            GateIn.BulkMissing(f[2].toInt().also { require(it in 1..255) }, f[3].toInt().also { require(it in 0..255) }, parts, seqs)
        }
        "MS" -> if (f.size == 3 && f[2] == "0") GateIn.MapStyle(0) else if (f.size == 23) {
            val n = f.subList(2, 11).map { it.toInt() }   // 样式号 x y w h 圆半径 车x 车y 米每像素x100
            val c = f.subList(11, 19).map { require(it.length == 6); it.toInt(16) }
            val wd = f.subList(19, 23).map { it.toInt() }
            require(n[0] in 1..0xFFFF)
            GateIn.MapStyle(n[0], n[1], n[2], n[3], n[4], n[5], n[6], n[7], n[8], c.subList(0, 4), c[4], c[5], c[6], c[7], wd[0], wd[1], wd[2], wd[3])
        } else null
        // 值可能是空串（齿比清掉时 "G,K,dt,"），不会带逗号
        "K" -> if (f.size == 4 && f[2].isNotEmpty()) GateIn.SettingIs(f[2], f[3]) else null
        "KE" -> if (f.size == 2) GateIn.SettingsEnd else null
        "B" -> if (f.size == 5) {
            val k = SensorKind.of(f[2]) ?: error("传感器类")
            val mac = f[3].takeIf { it.isNotEmpty() }?.also { require(MAC.matches(it)) }
            GateIn.Bind(k, mac, BindState.of(f[4].toInt()) ?: error("状态"))
        } else null
        "BE" -> if (f.size == 2) GateIn.BindsEnd else null
        "R" -> if (f.size == 3) GateIn.ResetDone(f[2].toInt()) else null
        "LR" -> if (f.size == 12) {
            val v = f.drop(2).map { it.toLong() }
            GateIn.Live(v[0], opt(v[1]), v[2].toInt(), v[3].toInt(), v[4].toInt(), v[5].toInt(), opt(v[6]), opt(v[7]), opt(v[8]), opt(v[9]))
        } else null
        "LM" -> if (f.size == 12) {
            val v = f.drop(2).map { it.toLong() }
            GateIn.LiveModel(v[0], opt(v[1]), opt(v[2]), opt(v[3]), opt(v[4]), v[5].toInt(), opt(v[6]), opt(v[7]), opt(v[8]), opt(v[9]))
        } else null
        "LG" -> if (f.size == 6) {
            val v = f.drop(2).map { it.toLong() }
            GateIn.LiveG(v[0], opt(v[1]), opt(v[2]), opt(v[3]))
        } else null
        else -> null
    }

    /** 固件的「无值」是 -1（倾角、g 值可以是负数，但固件只用 -1 表示没有：真值 -0.01 g 写成 -1 会被当成没有，误差可忽略） */
    private fun opt(v: Long): Int? = if (v == -1L) null else v.toInt()
}
