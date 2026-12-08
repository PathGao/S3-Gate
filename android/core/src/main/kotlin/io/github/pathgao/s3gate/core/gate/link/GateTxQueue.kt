package io.github.pathgao.s3gate.core.gate.link

/**
 * 发往仪表的发送队列（设计文档 4.2）。两条道：文字优先，二进制（'B'/'M' 分片）只在文字道空时发。
 * 文字道里同一「类」的消息只留最新一条，原位置替换（MotoNav 协议 1.7）。一次取一条，由传输层写完再取下一条。
 * 二进制道里也可以夹文字（[sendTextAfterBinary]）：要等前面的图片发完才发的消息（`#SN`、天气 `#W`）。
 * 不是线程安全的：只在会话的单线程里用。
 */
class GateTxQueue(private val maxText: Int = 120) {
    private val text = ArrayDeque<String>()

    /** 二进制道的一项：分片（[key] 用来作废同一栏 / 同一类型的旧片，[summary] 是协议日志里的摘要）或排在图片后面的文字 */
    private class Item(val bytes: ByteArray?, val text: String?, val key: String?, val summary: String?)
    private val binary = ArrayDeque<Item>()

    val isEmpty get() = text.isEmpty() && binary.isEmpty()
    val textCount get() = text.size
    val binaryEmpty get() = binary.isEmpty()

    fun sendText(msg: String) {
        // devlink 下行命令（`#DL,`）每条都要到，不做同类替换：wifi 后紧跟 ota 时不能把 wifi 顶掉
        val i = if (msg.startsWith(DEVLINK)) -1 else classOf(msg).let { k -> text.indexOfFirst { classOf(it) == k } }
        if (i >= 0) { text[i] = msg; return }
        if (text.size >= maxText) text.removeFirst()
        text.addLast(msg)
    }

    fun sendBinary(chunk: ByteArray, key: String? = null, summary: String? = null) { binary.addLast(Item(chunk, null, key, summary)) }

    /** 排在已有二进制分片之后的文字。同类的旧的一条（还没发）作废 */
    fun sendTextAfterBinary(msg: String) {
        val k = classOf(msg)
        binary.removeAll { it.text != null && classOf(it.text) == k }
        text.removeAll { classOf(it) == k }
        binary.addLast(Item(null, msg, null, null))
    }

    /** 二进制道里还有没发出的 [key] 分片（缺片回报时：原来那一轮还没发完就先不补） */
    fun hasBinary(key: String) = binary.any { it.key == key }

    /** 作废还没发出的同 key 分片 */
    fun dropBinary(key: String) { binary.removeAll { it.key == key } }

    /** 上一次 [next] 取出的是文字（协议日志据此记原文还是二进制摘要） */
    var lastText: String? = null; private set
    /** 上一次 [next] 取出的二进制分片带的摘要（一张图只有第一片有） */
    var lastSummary: String? = null; private set

    /** 下一条要写的字节；空时 null */
    fun next(): ByteArray? {
        lastSummary = null
        lastText = text.removeFirstOrNull()
        if (lastText != null) return lastText!!.toByteArray(Charsets.UTF_8)
        val it = binary.removeFirstOrNull() ?: return null
        if (it.text != null) { lastText = it.text; return it.text.toByteArray(Charsets.UTF_8) }
        lastSummary = it.summary
        return it.bytes
    }

    /** 断开时清空（MotoNav 协议 1.6） */
    fun clear() { text.clear(); binary.clear() }

    companion object {
        private const val DEVLINK = "#DL,"

        /**
         * 同类替换的「类」。
         * - `#S` 扩展取前 3 个字符（设计文档 4.2）；但 `#SK`、`#SB` 再带上第二段（键、传感器类），
         *   否则改亮度会把还没发出的改音量顶掉；`#SD` 带上模式，`#SP` 带上模式和表盘；
         *   `#SK?`、`#SP?` 查询各自一类，不和改值的命令互相顶掉
         * - `#WXRESET` 单独一类（不然按「前两个字符」会和 `#W` 天气顶掉）
         * - 其他 `#` 开头含逗号的取逗号前，不含逗号的取前两个字符（`#D37` → `#D`）
         * - `P` 心跳单独一类，其余（导航方向、`C`）都归 NAV
         */
        fun classOf(msg: String): String = when {
            msg == "#SK?" || msg == "#SP?" || msg == "#WXRESET" -> msg
            msg.startsWith("#SK,") || msg.startsWith("#SB,") || msg.startsWith("#SD,") -> msg.split(',').take(2).joinToString(",")
            msg.startsWith("#SP,") -> msg.split(',').take(3).joinToString(",")
            // 表盘列表的分片：同一模式、同一起点的才互相顶替（一份列表分几片，不能只剩最后一片）
            msg.startsWith("#SL,") -> msg.split(',').let { f -> "#SL,${f.getOrNull(1)},${if (f.size == 5) f[3] else "0"}" }
            msg.startsWith("#S") && msg.length >= 3 -> msg.substring(0, 3)
            msg.startsWith("#") -> msg.indexOf(',').let { c -> if (c > 0) msg.substring(0, c) else msg.take(2) }
            msg == "P" -> "P"
            else -> "NAV"
        }
    }
}
