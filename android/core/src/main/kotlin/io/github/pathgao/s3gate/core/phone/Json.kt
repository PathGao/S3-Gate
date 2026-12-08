package io.github.pathgao.s3gate.core.phone

/** 小 JSON 解析（天气接口的嵌套对象、数组）。对象 → Map，数组 → List，数字 → Double。:core 不依赖 org.json */
object Json {
    fun parse(s: String): Any? {
        var i = 0
        fun ws() { while (i < s.length && s[i].isWhitespace()) i++ }
        fun str(): String {
            i++
            val b = StringBuilder()
            while (true) {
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
        fun value(): Any? {
            ws()
            return when {
                s[i] == '{' -> {
                    i++; val m = linkedMapOf<String, Any?>(); ws()
                    if (s[i] == '}') { i++; return m }
                    while (true) {
                        ws(); val k = str(); ws(); require(s[i++] == ':'); m[k] = value(); ws()
                        if (s[i] == ',') { i++; continue }
                        require(s[i++] == '}'); return m
                    }
                }
                s[i] == '[' -> {
                    i++; val l = mutableListOf<Any?>(); ws()
                    if (s[i] == ']') { i++; return l }
                    while (true) {
                        l += value(); ws()
                        if (s[i] == ',') { i++; continue }
                        require(s[i++] == ']'); return l
                    }
                }
                s[i] == '"' -> str()
                s.startsWith("null", i) -> { i += 4; null }
                s.startsWith("true", i) -> { i += 4; true }
                s.startsWith("false", i) -> { i += 5; false }
                else -> { val st = i; while (i < s.length && s[i] in "+-0123456789.eE") i++; s.substring(st, i).toDouble() }
            }
        }
        return value()
    }

    @Suppress("UNCHECKED_CAST") fun obj(v: Any?): Map<String, Any?> = v as? Map<String, Any?> ?: emptyMap()
    @Suppress("UNCHECKED_CAST") fun arr(v: Any?): List<Any?> = v as? List<Any?> ?: emptyList()
    fun str(m: Map<String, Any?>, k: String): String? = m[k]?.toString()
    /** 和风的数字都是字符串（"temp": "23"） */
    fun int(m: Map<String, Any?>, k: String): Int? = when (val v = m[k]) { is Double -> v.toInt(); is String -> v.toDoubleOrNull()?.toInt(); else -> null }
    fun dbl(m: Map<String, Any?>, k: String): Double? = when (val v = m[k]) { is Double -> v; is String -> v.toDoubleOrNull(); else -> null }
}
