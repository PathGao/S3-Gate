package io.github.pathgao.s3gate.core.devlink

/**
 * devlink 现场调试回传（docs/devlink.md）里 App 这一段的纯逻辑。App 对帧内容无知：
 * 上行只看首字节是不是 0x01，下行只检查是不是合法 JSON 对象、写得下一次 BLE 写。
 */
object Devlink {
    /** devlink 上行帧的首字节（协议第 1 节）。文字通知首字节都是可打印字符 */
    const val FRAME_START: Byte = 0x01
    /** 下行命令写给仪表时加的前缀（协议第 2 节） */
    const val PREFIX = "#DL,"

    /** 这条 BLE 通知是 devlink 帧：交给中转，不进文字解析 */
    fun isFrame(b: ByteArray) = b.isNotEmpty() && b[0] == FRAME_START

    /** 一次 ATT 写能带的字节数：MTU 减 3 字节 ATT 头 */
    fun writable(mtu: Int) = mtu - 3

    sealed interface Down {
        /** 要写给仪表的整条文字（带 `#DL,`） */
        data class Ok(val text: String) : Down
        data class Rejected(val why: String) : Down
    }

    /** MQTT `down` 收到的 JSON → 写给仪表的 `#DL,<json>`。不是 JSON 对象，或加上前缀后超过一次写的长度，就拒绝 */
    fun downlink(json: String, mtu: Int): Down {
        if (!StrictJson.isObject(json)) return Down.Rejected("不是合法的 JSON 对象")
        val text = PREFIX + json
        val n = text.toByteArray(Charsets.UTF_8).size
        val max = writable(mtu)
        if (n > max) return Down.Rejected("$n 字节，超过一次写的 $max 字节（MTU $mtu）")
        return Down.Ok(text)
    }

    /** 「发给仪表」按钮的热点命令：`{"op":"wifi","ssid":…,"pass":…}`（协议第 2 节） */
    fun wifi(ssid: String, pass: String) = """{"op":"wifi","ssid":${quote(ssid)},"pass":${quote(pass)}}"""

    /** App 状态（保留消息，协议第 3 节） */
    fun appStatus(ble: Boolean, unixS: Long) = """{"online":1,"ble":${if (ble) 1 else 0},"t":$unixS}"""
    const val APP_OFFLINE = """{"online":0}"""

    private val NAME = Regex("""S3-Gate-([0-9A-Za-z]+)""")

    /** 设备 id：蓝牙名 `S3-Gate-XXXX` 的 `XXXX`（协议第 3 节）。名字不对返回 null */
    fun deviceId(name: String?): String? = name?.let { NAME.find(it)?.groupValues?.get(1) }

    fun upTopic(id: String) = "s3g/$id/up"
    fun downTopic(id: String) = "s3g/$id/down"
    fun appTopic(id: String) = "s3g/$id/app"

    /**
     * 证书指纹：去掉冒号、空格，转小写；必须是 64 位十六进制（SHA-256）。空串返回 ""（没填），格式不对返回 null
     */
    fun normalizePin(s: String): String? {
        val t = s.filterNot { it == ':' || it.isWhitespace() }.lowercase()
        if (t.isEmpty()) return ""
        return t.takeIf { it.length == 64 && it.all { c -> c in '0'..'9' || c in 'a'..'f' } }
    }

    /** JSON 字符串字面量：转义引号、反斜杠和控制字符，其余字符原样（UTF-8） */
    fun quote(s: String) = buildString {
        append('"')
        for (c in s) when {
            c == '"' -> append("\\\"")
            c == '\\' -> append("\\\\")
            c == '\n' -> append("\\n")
            c == '\r' -> append("\\r")
            c == '\t' -> append("\\t")
            c < ' ' -> append("\\u%04x".format(c.code))
            else -> append(c)
        }
        append('"')
    }
}

/** 严格的 JSON 校验（RFC 8259）：只回答「是不是一个完整的 JSON 对象」，不建对象 */
internal object StrictJson {
    fun isObject(s: String): Boolean {
        val p = P(s)
        return runCatching { p.ws(); if (p.peek() != '{') return false; p.value(); p.ws(); p.i == s.length }.getOrDefault(false)
    }

    private class P(val s: String) {
        var i = 0
        fun peek(): Char = if (i < s.length) s[i] else throw IllegalArgumentException("到头了")
        fun take(): Char = peek().also { i++ }
        fun ws() { while (i < s.length && s[i] in " \t\r\n") i++ }
        fun expect(c: Char) { require(take() == c) }

        fun value() {
            ws()
            when (peek()) {
                '{' -> { i++; ws(); if (peek() == '}') { i++; return }
                    while (true) { ws(); string(); ws(); expect(':'); value(); ws(); if (take() == '}') return else require(s[i - 1] == ',') } }
                '[' -> { i++; ws(); if (peek() == ']') { i++; return }
                    while (true) { value(); ws(); if (take() == ']') return else require(s[i - 1] == ',') } }
                '"' -> string()
                't' -> lit("true"); 'f' -> lit("false"); 'n' -> lit("null")
                else -> number()
            }
        }

        fun lit(w: String) { require(s.startsWith(w, i)); i += w.length }

        fun string() {
            expect('"')
            while (true) {
                val c = take()
                when {
                    c == '"' -> return
                    c < ' ' -> throw IllegalArgumentException("字符串里有控制字符")
                    c == '\\' -> when (take()) {
                        '"', '\\', '/', 'b', 'f', 'n', 'r', 't' -> {}
                        'u' -> repeat(4) { require(take().let { h -> h in '0'..'9' || h in 'a'..'f' || h in 'A'..'F' }) }
                        else -> throw IllegalArgumentException("错误的转义")
                    }
                }
            }
        }

        fun number() {
            if (peek() == '-') i++
            if (peek() == '0') i++ else digits()
            if (i < s.length && s[i] == '.') { i++; digits() }
            if (i < s.length && (s[i] == 'e' || s[i] == 'E')) { i++; if (peek() == '+' || peek() == '-') i++; digits() }
        }

        fun digits() { require(peek() in '0'..'9'); while (i < s.length && s[i] in '0'..'9') i++ }
    }
}
