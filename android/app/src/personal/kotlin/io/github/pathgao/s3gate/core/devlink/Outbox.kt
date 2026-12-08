package io.github.pathgao.s3gate.core.devlink

import java.io.File

/** 盘上的一帧。[dev] 是帧来自哪台仪表（MQTT 主题 `s3g/<dev>/up` 的那段）；旧格式的记录没有，为 null */
class Stored(val seq: Long, val dev: String?, val bytes: ByteArray)

/** 上行帧落盘的地方。[seq] 单调递增，按 [seq] 排序就是到达顺序 */
interface OutboxStore {
    /** 盘上现有的帧，按 seq 从小到大 */
    fun load(): List<Stored>
    fun put(seq: Long, dev: String, bytes: ByteArray)
    fun remove(seq: Long, dev: String?)
}

/**
 * 一帧一个文件，文件名 `<16 位十六进制 seq>.<设备 id>.dl`（字典序 = 数值序）。
 * 旧版本的 `<seq>.bin` 不知道是哪台仪表的，读出来 dev 为 null，由 [Outbox] 丢弃。
 */
class DirStore(private val dir: File) : OutboxStore {
    init { dir.mkdirs() }

    override fun load(): List<Stored> =
        (dir.listFiles { f -> f.name.endsWith(EXT) || f.name.endsWith(OLD_EXT) } ?: emptyArray()).mapNotNull { f ->
            val parts = f.name.split('.')
            val seq = parts[0].toLongOrNull(16) ?: return@mapNotNull null
            val dev = if (f.name.endsWith(EXT) && parts.size == 3) parts[1] else null
            val b = runCatching { f.readBytes() }.getOrNull()?.takeIf { it.isNotEmpty() } ?: run { f.delete(); return@mapNotNull null }
            Stored(seq, dev, b)
        }.sortedBy { it.seq }

    override fun put(seq: Long, dev: String, bytes: ByteArray) {
        require(dev.isNotEmpty() && dev.all { it in '0'..'9' || it in 'a'..'z' || it in 'A'..'Z' }) { "设备 id 只能是字母数字：$dev" }
        val tmp = File(dir, "%016x.tmp".format(seq))
        tmp.writeBytes(bytes)
        tmp.renameTo(file(seq, dev))
    }

    override fun remove(seq: Long, dev: String?) { file(seq, dev).delete() }

    private fun file(seq: Long, dev: String?) =
        if (dev == null) File(dir, "%016x$OLD_EXT".format(seq)) else File(dir, "%016x.$dev$EXT".format(seq))

    private companion object {
        const val EXT = ".dl"
        const val OLD_EXT = ".bin"
    }
}

/**
 * 上行帧的发件箱（协议第 3 节「没网时落盘排队，有网后按顺序补发」）。
 *
 * ```
 * BLE 帧 ─offer(dev)─▶ [ 最老 … 最新 ] ─peek(n)─▶ 发到 s3g/<帧的 dev>/up ─PUBACK─▶ ack(seq) 删掉 ≤ seq 的
 *                       满了丢最老的，dropped + 1
 * ```
 * 每帧记着它来自哪台仪表：离线时换绑了仪表，补发的旧帧仍发到旧仪表的主题。
 * 旧格式（没记设备）的盘上记录分不清是哪台的，启动时丢掉，计入 [dropped]。
 * 在线时帧只在内存里过一下；断开时（[offer] 的 persist = true，或 [persistAll]）写盘，进程被杀后下次启动从盘上接着发。
 * 不是线程安全的：只在中转的单线程里用。
 */
class Outbox(private val store: OutboxStore, val capacity: Int = DEFAULT_CAPACITY) {
    class Frame(val seq: Long, val dev: String, val bytes: ByteArray, var saved: Boolean)

    private val q = ArrayDeque<Frame>()
    private var nextSeq = 0L

    /** 满了丢掉的帧数（本次进程） */
    var dropped = 0L; private set

    val size get() = q.size

    init {
        var last = -1L
        store.load().forEach { r ->
            last = maxOf(last, r.seq)
            val d = r.dev
            if (d == null) { runCatching { store.remove(r.seq, null) }; dropped++ }
            else q.addLast(Frame(r.seq, d, r.bytes, true))
        }
        nextSeq = last + 1
        while (q.size > capacity) dropOldest()
    }

    /** 收到仪表 [dev] 的一帧。[persist] = 现在没连上 MQTT，要落盘 */
    fun offer(dev: String, bytes: ByteArray, persist: Boolean) {
        while (q.size >= capacity) dropOldest()
        val f = Frame(nextSeq++, dev, bytes, false)
        q.addLast(f)
        if (persist) save(f)
    }

    /** 断开了：内存里还没发出去的都写盘 */
    fun persistAll() { q.forEach { if (!it.saved) save(it) } }

    /** 最老的 [n] 帧（不删，等 [ack]） */
    fun peek(n: Int): List<Frame> = q.take(n)

    /** broker 确认收到了 seq ≤ [upTo] 的帧：删掉。这期间已被挤掉的不再管 */
    fun ack(upTo: Long) {
        while (q.isNotEmpty() && q.first().seq <= upTo) remove(q.removeFirst())
    }

    private fun dropOldest() { remove(q.removeFirst()); dropped++ }
    private fun save(f: Frame) { runCatching { store.put(f.seq, f.dev, f.bytes) }.onSuccess { f.saved = true } }
    private fun remove(f: Frame) { if (f.saved) runCatching { store.remove(f.seq, f.dev) } }

    companion object {
        /** 一帧最多约 500 字节，1 万帧约 5 MB；按协议 4 KB/s 的上限能顶十几分钟断网，平时日志、指标远低于这个速度 */
        const val DEFAULT_CAPACITY = 10_000
    }
}
