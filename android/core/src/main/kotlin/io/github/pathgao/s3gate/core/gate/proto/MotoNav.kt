package io.github.pathgao.s3gate.core.gate.proto

/**
 * MotoNav 原命令里 B5 用到的（导航、天气、音乐、来电、日夜），格式照 docs/motonav-protocol.md 第 2 节逐条写，
 * 加上 S3 扩展的通知 `#SN`（设计文档 6.3）。只编码，不带状态；节拍、去重在 [io.github.pathgao.s3gate.core.nav.NavBridge] 这些地方。
 */
object MotoNav {
    // ---- 2.1、2.2 导航方向、控制 ----

    /** 方向码：L R SL SR U S A（协议 2.1） */
    enum class Dir(val code: String) { L("L"), R("R"), SL("SL"), SR("SR"), U("U"), S("S"), A("A") }

    /**
     * `方向,距离[,角度]`。距离 ≥ 1000 米时四舍五入到 100 米（协议 2.1）。角度对 L/R/SL/SR 给，负 = 向左，
     * 符号要和方向一致（仪表不一致时用默认角），这里夹到 ±150。U 的角度是 S3 扩展：正 = 右掉头，发 `U,距离,180`；
     * 左掉头不带角度（原版和旧仪表都当左掉头）
     */
    fun nav(dir: Dir, distM: Int, angle: Int? = null): String {
        val d = distM.coerceAtLeast(0).let { if (it >= 1000) (it + 50) / 100 * 100 else it }
        val a = when (dir) {
            in ANGLED -> angle?.coerceIn(-150, 150)
            Dir.U -> angle?.takeIf { it > 0 }?.let { 180 }
            else -> null
        }
        return if (a != null) "${dir.code},$d,$a" else "${dir.code},$d"
    }

    private val ANGLED = setOf(Dir.L, Dir.R, Dir.SL, Dir.SR)

    const val ARRIVE = "A,0"
    const val CLEAR = "C"
    const val HEARTBEAT = "P"

    // ---- 2.3 行车信息 ----

    /** `#k,限速,距离`（距离取整到 10 米）/ `#k` 收起 */
    fun limit(kmh: Int, distM: Int) = "#k,$kmh,${round10(distM)}"
    const val LIMIT_OFF = "#k"

    /**
     * `#j,编码`：每车道两个十六进制字符（背景方向码、推荐方向码，无效 f），最多 8 车道 / `#j` 收起。
     * 方向码 0..14 以外的当无效
     */
    fun lanes(bg: List<Int>, front: List<Int>): String {
        val n = minOf(bg.size, 8)
        val sb = StringBuilder("#j,")
        for (i in 0 until n) { sb.append(hex(bg[i])); sb.append(hex(front.getOrElse(i) { 0xF })) }
        return sb.toString()
    }
    const val LANES_OFF = "#j"
    private fun hex(v: Int) = if (v in 0..14) "%x".format(v) else "f"

    /** `#e,剩余米,到达HHMM,红绿灯数` */
    fun trip(remainM: Int, etaHhmm: Int, lights: Int) = "#e,${remainM.coerceAtLeast(0)},$etaHhmm,${lights.coerceAtLeast(0)}"

    /** `#g,米`（≤ 300 才发，取整到 10）/ `#g` 收起 */
    fun light(distM: Int) = "#g,${round10(distM)}"
    const val LIGHT_OFF = "#g"

    fun rerouting(on: Boolean) = "#y,${if (on) 1 else 0}"
    /** `#h,分钟` / `#h` */
    fun faster(min: Int) = "#h,$min"
    const val FASTER_OFF = "#h"
    fun gpsWeak(on: Boolean) = "#x,${if (on) 1 else 0}"

    /** 一段不畅通路段：离路线起点 [a, b) 米，状态 2 缓行 3 拥堵 4 严重 */
    data class Jam(val a: Int, val b: Int, val st: Int)

    /** `#u,起,止,状态,...`，整串 ≤ 480 字节（多的段丢掉）/ `#u` */
    fun traffic(jams: List<Jam>): String {
        if (jams.isEmpty()) return TRAFFIC_OFF
        val sb = StringBuilder("#u")
        for (j in jams.take(40)) {
            val part = ",${j.a},${j.b},${j.st}"
            if (sb.length + part.length > 480) break
            sb.append(part)
        }
        return sb.toString()
    }
    const val TRAFFIC_OFF = "#u"

    /** 一个电子眼 / 道路安全提示：平面坐标（米，和 `#p` 同一坐标系），限速（0 无），图标 0–25 */
    data class Cam(val x: Int, val y: Int, val limit: Int, val icon: Int)

    /** `#c,坐标系,x,y,限速,图标,...`，最多 10 个 / `#c` */
    fun cams(frame: Int, cams: List<Cam>): String =
        if (cams.isEmpty()) CAMS_OFF else cams.take(10).joinToString("", prefix = "#c,$frame") { ",${it.x},${it.y},${it.limit},${it.icon.coerceIn(0, 25)}" }
    const val CAMS_OFF = "#c"

    /** `#z,1/0` 巡航（不设目的地）开 / 关（协议 2.5，G6） */
    fun cruise(on: Boolean) = "#z,${if (on) 1 else 0}"

    /** `#O米/分钟/最高车速`（无逗号，到达时在 `A,0` 之前发） */
    fun stats(m: Int, min: Int, maxKmh: Int) = "#O$m/$min/$maxKmh"
    const val WAYPOINT = "#J"
    /** `#o`（无逗号）：不显示原路线，清掉 'M' type 4（G16，仪表能力位 19 才发） */
    const val GHOST_OFF = "#o"

    // ---- 2.5 日夜 ----
    fun night(on: Boolean) = "#n,${if (on) 1 else 0}"
    /** `#Q,1/0` 弯道急缓上色（G8，仪表默认关） */
    fun curve(on: Boolean) = "#Q,${if (on) 1 else 0}"
    /** `#w,1/0` 清爽模式：地图照画，叠加、限速牌、行程信息不画（G14） */
    fun clean(on: Boolean) = "#w,${if (on) 1 else 0}"

    // ---- 2.8 来电 ----

    /** `#i,1,号码`：号码只留数字和 +，截到 16 字符 */
    fun callStart(number: String?) = "#i,1," + (number ?: "").filter { it.isDigit() || it == '+' }.take(16)
    const val CALL_END = "#i,0"

    // ---- 2.9 天气 ----

    /** 逐小时一组：时、图标、温度、降水概率；按天一组：星期(1=周一)、图标、最高、最低 */
    data class WxGroup(val a: Int, val icon: Int, val b: Int, val c: Int)

    /** `#W,图标,温度,HH:MM,模式,N,…`：[hourly] 时最多 6 组，按天最多 4 组 */
    fun weather(icon: Int, temp: Int, hhmm: String, hourly: Boolean, groups: List<WxGroup>): String {
        val g = groups.take(if (hourly) 6 else 4)
        val sb = StringBuilder("#W,${icon.coerceIn(0, 11)},$temp,$hhmm,${if (hourly) 'H' else 'D'},${g.size}")
        g.forEach { sb.append(",${it.a},${it.icon.coerceIn(0, 11)},${it.b},${it.c}") }
        return sb.toString()
    }

    /** `#WX,AQI,预警数,预警级别,雨量格数,预警标题哈希,雨量…`：雨量单位 0.01 mm/5 分钟，-1 没有，最多 24 格 */
    fun weatherExtra(aqi: Int, alerts: Int, level: Int, alertHash: Long, rain: List<Int>): String {
        val r = rain.take(24)
        return "#WX,$aqi,$alerts,$level,${r.size},$alertHash" + r.joinToString("") { ",${it.coerceIn(-1, 9999)}" }
    }
    const val WEATHER_RESET = "#WXRESET"

    // ---- 2.10 音乐 ----

    /** `#Z,有会话,播放中,按钮掩码` */
    fun music(have: Boolean, playing: Boolean, actions: Int = if (have) 7 else 0) = "#Z,${b(have)},${b(playing)},$actions"
    /** `#ZACK,n`：2 已收到 3 播放器已响应 4 无变化/失败 5 没有可控播放器 */
    fun musicAck(n: Int) = "#ZACK,$n"

    // ---- S3 扩展：环岛（协议 2.17 `#SC`） ----

    /** 环岛旋向：1 逆时针（右侧通行，国内），2 顺时针（左侧通行） */
    enum class Ring(val code: Int) { CCW(1), CW(2) }

    /**
     * `#SC,旋向[,出口转角]` / `#SC,0`（这一步不是环岛）。出口转角相对进环方向，负左正右，±180 掉头，-180..180；
     * 不知道出口给 null。方向码照发一份能独立看懂的（`L`/`R`/`S`/`SR`/`U`），不认 `#SC` 的旧仪表画普通箭头
     */
    fun ring(ring: Ring, exitDeg: Int? = null) =
        if (exitDeg == null) "#SC,${ring.code}" else "#SC,${ring.code},${exitDeg.coerceIn(-180, 180)}"
    const val RING_OFF = "#SC,0"
    /** 导航心跳（S3 扩展，协议 2.x「#SA」）：高德还在出导航 */
    const val NAV_ALIVE = "#SA"

    // ---- S3 扩展：通知（设计文档 6.3） ----

    /** 通知来自哪种 App（`#SN` 第二项） */
    enum class NoteApp(val code: Int, val label: String) { OTHER(0, "其他"), WECHAT(1, "微信"), QQ(2, "QQ"), SMS(3, "短信"), DINGTALK(4, "钉钉"), CALENDAR(5, "日历") }

    /** `#SN,<编号 1-255>,<App 代码>,<标志>`；标志位 0 = 静音 */
    fun note(id: Int, app: NoteApp, muted: Boolean): String {
        require(id in 1..255)
        return "#SN,$id,${app.code},${if (muted) 1 else 0}"
    }
    const val NOTE_OFF = "#SN,0"

    /** 'B' 图片栏（协议 2.14、设计文档 6.3） */
    object Slot {
        const val ROAD = 0; const val BOTTOM = 1; const val CALLER = 2
        const val WX_PLACE = 3; const val WX_WIND = 4; const val SONG = 5; const val ARTIST = 6
        const val WX_RAIN = 7; const val WX_AIR = 8; const val WX_ALERT_TITLE = 9; const val WX_ALERT_TEXT = 10; const val WX_ALERT_ADVICE = 11
        const val NOTE_TITLE = 12; const val NOTE_BODY = 13
    }

    private fun b(v: Boolean) = if (v) 1 else 0
    private fun round10(m: Int) = (m.coerceAtLeast(0) + 5) / 10 * 10
}
