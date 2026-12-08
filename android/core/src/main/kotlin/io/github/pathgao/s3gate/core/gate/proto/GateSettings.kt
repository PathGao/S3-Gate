package io.github.pathgao.s3gate.core.gate.proto

/** 设置键分组，对应「仪表设置」页的三张卡 */
enum class SettingGroup(val label: String) { GENERAL("通用"), BIKE("自行车"), CAR("汽车") }

/** 值怎么改：滑条（松手才发）、几个选项、数字、齿比/档位比字符串 */
enum class SettingKind { SLIDER, CHOICE, NUMBER, TEXT }

/**
 * 一个设置键（设计文档 6.5）。协议里的值是整数（小数乘 [scale]）或字符串（齿比 dt、档位比 gr）。
 * 范围和「0 = 没填/关」照固件 main/s3ext.c 的 KEYS 表，两边校验一致：App 先挡住明显不合法的，仪表再校验一次，
 * 不合法时仪表回报原值，App 以 G,K 为准。
 */
data class SettingKey(
    val key: String,
    val label: String,
    val group: SettingGroup,
    val kind: SettingKind,
    /** 显示单位（已经除过 [scale]） */
    val unit: String = "",
    /** 协议里的整数范围（乘过 [scale]）。TEXT 键不用 */
    val min: Int = 0,
    val max: Int = 0,
    /** 协议值 = 显示值 × scale */
    val scale: Int = 1,
    /** 0 也合法，表示没填或关 */
    val zeroOff: Boolean = false,
    /** CHOICE 的选项：协议值到文字 */
    val choices: List<Pair<Int, String>> = emptyList(),
    /** 一句说明（列表行的副标题） */
    val hint: String? = null,
) {
    /** 协议值（字符串）合不合法 */
    fun valid(v: String): Boolean = when (kind) {
        SettingKind.TEXT -> if (key == "dt") GateSettings.validGearing(v) else GateSettings.validRatios(v)
        else -> v.toIntOrNull()?.let { (zeroOff && it == 0) || it in min..max } ?: false
    }

    /** 协议值 → 显示文字；没收到回报是「--」 */
    fun show(v: String?): String {
        if (v == null) return "--"
        val n = v.toIntOrNull()
        return when {
            kind == SettingKind.TEXT -> v.ifEmpty { "没填" }
            n == null -> v
            kind == SettingKind.CHOICE -> choices.firstOrNull { it.first == n }?.second ?: "$n$unit"
            zeroOff && n == 0 -> if (key.startsWith("al_") || key.startsWith("sh_")) "关" else if (key == "brn") "不自动降" else "没填"
            scale == 1 -> "$n$unit"
            else -> fmt(n.toDouble() / scale) + unit
        }
    }

    /** 滑条松手时的值 → 协议值：能写 0 的滑条从 0 拉起，落在 1..min-1 的空档按近的一头取 0 或 min */
    fun fromSlider(x: Float): String {
        val v = x.toInt()
        return (if (zeroOff && v in 1 until min) (if (v * 2 < min) 0 else min) else v).toString()
    }

    /** 滑条的起点：能写 0 的从 0 起 */
    val sliderMin get() = if (zeroOff) 0 else min

    /** 输入框里用户写的显示值 → 协议值；写不对返回 null */
    fun fromInput(text: String): String? {
        val t = text.trim()
        if (kind == SettingKind.TEXT) return t.takeIf { valid(it) }
        val d = t.toDoubleOrNull() ?: return null
        val v = Math.round(d * scale).toInt()
        return v.toString().takeIf { valid(it) }
    }

    /** 协议值 → 输入框初值 */
    fun toInput(v: String?): String {
        val n = v?.toIntOrNull() ?: return v.orEmpty()
        return if (scale == 1) "$n" else fmt(n.toDouble() / scale)
    }

    private fun fmt(d: Double): String {
        val s = "%.${scale.toString().length - 1}f".format(d)
        return s.trimEnd('0').trimEnd('.')
    }
}

object GateSettings {
    private val G = SettingGroup.GENERAL
    private val B = SettingGroup.BIKE
    private val C = SettingGroup.CAR

    /** 设计文档 6.5 的全表，按页面上的顺序 */
    val ALL: List<SettingKey> = listOf(
        SettingKey("br", "亮度", G, SettingKind.SLIDER, "%", 5, 100),
        // 夜间档（G2 自动亮度，固件 main/autobri.h）：0 = 夜里不自动降，日夜都用 br。老固件不回报这一键
        SettingKey("brn", "夜间亮度", G, SettingKind.SLIDER, "%", 5, 100, zeroOff = true,
            hint = "夜里仪表自动降到这个亮度，白天用上面的亮度。拉到最左 = 不自动降"),
        SettingKey("vol", "音量", G, SettingKind.SLIDER, "%", 0, 100),
        SettingKey("slp", "自动熄屏", G, SettingKind.CHOICE, " 秒", choices = listOf(0 to "不熄", 30 to "30 秒", 60 to "1 分钟", 120 to "2 分钟", 300 to "5 分钟", 600 to "10 分钟", 1800 to "30 分钟"),
            min = 0, max = 3600, hint = "没有车速、没碰屏幕这么久后熄屏"),
        SettingKey("un", "单位", G, SettingKind.CHOICE, choices = listOf(0 to "公制", 1 to "英制"), min = 0, max = 1),
        SettingKey("nig", "日夜", G, SettingKind.CHOICE, choices = listOf(0 to "跟手机", 1 to "白天", 2 to "夜间"), min = 0, max = 2,
            hint = "有日夜两套皮肤的表盘跟着换"),

        SettingKey("whl", "轮周长", B, SettingKind.NUMBER, " mm", 1000, 3000, hint = "速度传感器算车速用"),
        SettingKey("hrm", "最大心率", B, SettingKind.NUMBER, " bpm", 100, 230, zeroOff = true),
        SettingKey("ftp", "FTP", B, SettingKind.NUMBER, " W", 50, 2000, zeroOff = true),
        SettingKey("cp", "CP", B, SettingKind.NUMBER, " W", 50, 2000, zeroOff = true, hint = "临界功率"),
        SettingKey("wp", "W'", B, SettingKind.NUMBER, " J", 1000, 100000, zeroOff = true, hint = "临界功率以上能做的功"),
        SettingKey("fit", "CP/W' 拟合时间", B, SettingKind.NUMBER, "", 0, Int.MAX_VALUE, hint = "UTC 秒，0 = 手填。拟合在记录分析里做（B7）"),
        SettingKey("kg", "体重", B, SettingKind.NUMBER, " kg", 200, 2500, scale = 10),
        SettingKey("bkg", "车重", B, SettingKind.NUMBER, " kg", 30, 500, scale = 10),
        SettingKey("cda", "风阻系数 CdA", B, SettingKind.NUMBER, " m²", 100, 1000, scale = 1000),
        SettingKey("crr", "滚阻系数 Crr", B, SettingKind.NUMBER, "", 10, 300, scale = 10000),
        SettingKey("base", "基准功率", B, SettingKind.NUMBER, " W", 50, 2000, zeroOff = true),
        SettingKey("dt", "齿比", B, SettingKind.TEXT, hint = "牙盘/牙盘:飞轮/飞轮/…，例如 34/50:34/30/27/24/21/19/17/15/13/12/11"),

        SettingKey("tank", "油箱容量", C, SettingKind.NUMBER, " L", 20, 150, zeroOff = true, hint = "填上后仪表会显示续航"),
        SettingKey("l100", "平均油耗", C, SettingKind.NUMBER, " L/100km", 30, 300, scale = 10, zeroOff = true, hint = "没填时仪表按 8 算"),
        SettingKey("fuel", "燃料", C, SettingKind.CHOICE, choices = listOf(0 to "汽油", 1 to "柴油"), min = 0, max = 1),
        SettingKey("gr", "档位比", C, SettingKind.TEXT, hint = "每档 转速/车速 ×1000，用 / 隔开，最多 8 档"),
        SettingKey("al_cool", "水温报警", C, SettingKind.NUMBER, " ℃", 50, 150, zeroOff = true, hint = "0 = 关"),
        SettingKey("al_volt", "电压报警", C, SettingKind.NUMBER, " V", 50, 200, scale = 10, zeroOff = true, hint = "低于这个电压报警，0 = 关"),
        SettingKey("al_rpm", "转速报警", C, SettingKind.NUMBER, " rpm", 1000, 12000, zeroOff = true, hint = "0 = 关"),
        SettingKey("sh_up", "升档转速", C, SettingKind.NUMBER, " rpm", 1000, 12000, zeroOff = true, hint = "换挡推荐，0 = 关"),
        SettingKey("sh_dn", "降档转速", C, SettingKind.NUMBER, " rpm", 500, 12000, zeroOff = true, hint = "换挡推荐，0 = 关"),
        SettingKey("ctmp", "车内温度来源", C, SettingKind.CHOICE, choices = listOf(0 to "仪表内传感器", 1 to "车外温度"), min = 0, max = 1),
    )

    private val byKey = ALL.associateBy { it.key }
    fun of(key: String): SettingKey? = byKey[key]

    /** 齿比：「前/前:后/后」，牙盘 1–3 个、飞轮 1–13 个，每个 5..80；空串 = 清掉（固件 s3cfg_parse_dt） */
    fun validGearing(v: String): Boolean {
        if (v.isEmpty()) return true
        if (v.length > 63) return false
        val parts = v.split(':')
        if (parts.size != 2) return false
        val f = list(parts[0], 5, 80) ?: return false
        val r = list(parts[1], 5, 80) ?: return false
        return f.size in 1..3 && r.size in 1..13
    }

    /** 档位比：1..8 个 1..1000000 的整数，用 / 隔开；空串 = 清掉 */
    fun validRatios(v: String): Boolean {
        if (v.isEmpty()) return true
        if (v.length > 63) return false
        return list(v, 1, 1_000_000)?.size in 1..8
    }

    private fun list(s: String, lo: Int, hi: Int): List<Int>? {
        val items = s.split('/')
        if (items.any { it.isEmpty() }) return null
        return items.map { it.toIntOrNull()?.takeIf { n -> n in lo..hi } ?: return null }
    }
}
