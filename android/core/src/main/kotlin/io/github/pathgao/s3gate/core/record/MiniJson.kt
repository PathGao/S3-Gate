package io.github.pathgao.s3gate.core.record

/**
 * 只认扁平 JSON 对象（值是字符串、数字、true/false、null）。meta.json 和索引用它；
 * :core 是纯 JVM，没有 org.json，kotlinx-serialization 运行库本机缓存里没有（B3.md）。
 */
object MiniJson {
    fun write(m: Map<String, Any?>): String = m.entries.joinToString(",\n  ", "{\n  ", "\n}\n") { (k, v) -> "${str(k)}: ${value(v)}" }

    private fun value(v: Any?): String = when (v) {
        null -> "null"
        is Boolean -> v.toString()
        is Int, is Long -> v.toString()
        is Double -> if (v.isFinite()) (if (v == Math.rint(v) && kotlin.math.abs(v) < 1e15) v.toLong().toString() else v.toString()) else "null"
        is Float -> value(v.toDouble())
        else -> str(v.toString())
    }

    private fun str(s: String) = buildString {
        append('"')
        s.forEach { c ->
            when (c) {
                '"' -> append("\\\""); '\\' -> append("\\\\"); '\n' -> append("\\n"); '\r' -> append("\\r"); '\t' -> append("\\t")
                else -> if (c < ' ') append("\\u%04x".format(c.code)) else append(c)
            }
        }
        append('"')
    }

    /** 解析扁平对象；数字统一成 Double，格式不对抛异常 */
    fun parse(s: String): Map<String, Any?> {
        var i = 0
        fun ws() { while (i < s.length && s[i].isWhitespace()) i++ }
        fun expect(c: Char) { ws(); require(i < s.length && s[i] == c) { "第 $i 个字符应为 $c" }; i++ }
        fun string(): String {
            expect('"')
            val b = StringBuilder()
            while (true) {
                require(i < s.length) { "字符串没结束" }
                val c = s[i++]
                when (c) {
                    '"' -> return b.toString()
                    '\\' -> when (val e = s[i++]) {
                        'n' -> b.append('\n'); 'r' -> b.append('\r'); 't' -> b.append('\t'); 'b' -> b.append('\b'); 'f' -> b.append('\u000c')
                        'u' -> { b.append(s.substring(i, i + 4).toInt(16).toChar()); i += 4 }
                        else -> b.append(e)
                    }
                    else -> b.append(c)
                }
            }
        }
        val out = linkedMapOf<String, Any?>()
        expect('{'); ws()
        if (s[i] == '}') return out
        while (true) {
            val k = string(); expect(':'); ws()
            out[k] = when {
                s[i] == '"' -> string()
                s.startsWith("null", i) -> { i += 4; null }
                s.startsWith("true", i) -> { i += 4; true }
                s.startsWith("false", i) -> { i += 5; false }
                else -> { val st = i; while (i < s.length && s[i] in "+-0123456789.eE") i++; s.substring(st, i).toDouble() }
            }
            ws()
            if (s[i] == ',') { i++; continue }
            expect('}'); return out
        }
    }
}
