package io.github.pathgao.s3gate.core.gate.log

import java.time.Instant
import java.time.ZoneId
import java.time.format.DateTimeFormatter

/** 一条协议日志。[tx] true = 手机 → 仪表 */
data class LogLine(val wallMs: Long, val tx: Boolean, val text: String)

/**
 * 协议日志（设计文档 S19、第 7 节「仪表预览联调」）：手机和仪表之间来往的每一条，环形缓冲只留最近 [capacity] 条。
 * 导出格式就是 tools/preview.sh --replay 读的格式：
 *
 * ```
 * ; 注释行
 * 12:00:00.050 > #TM,1796500000,480      > 手机 → 仪表
 * 12:00:00.120 < G,H,1,0.4.0,…           < 仪表 → 手机
 * 12:00:01.510 > [二进制 B 1880 字节]      二进制包只记摘要，replay 跳过
 * ```
 * 不是线程安全的：只在会话的单线程里写，界面拿 [snapshot]。
 */
class ProtoLog(private val capacity: Int = 2000) {
    private val lines = ArrayDeque<LogLine>()
    /** 每加一条加 1，界面据此刷新 */
    var version = 0L; private set

    fun add(wallMs: Long, tx: Boolean, text: String) {
        if (lines.size >= capacity) lines.removeFirst()
        // 一行一条：换行和 | 不会出现在协议里，真出现了也不能把日志格式弄乱
        lines.addLast(LogLine(wallMs, tx, text.replace('\n', ' ').replace('\r', ' ')))
        version++
    }

    /** 二进制包：'B' 文字图片、'M' 大块数据，只记类型和长度 */
    fun addBinary(wallMs: Long, tx: Boolean, bytes: ByteArray) {
        val kind = bytes.firstOrNull()?.toInt()?.toChar()?.takeIf { it == 'B' || it == 'M' }?.toString() ?: "?"
        add(wallMs, tx, "[二进制 $kind ${bytes.size} 字节]")
    }

    fun clear() { lines.clear(); version++ }

    val size get() = lines.size

    fun snapshot(): List<LogLine> = lines.toList()

    companion object {
        private val TIME = DateTimeFormatter.ofPattern("HH:mm:ss.SSS")

        fun line(l: LogLine, zone: ZoneId): String =
            "${TIME.format(Instant.ofEpochMilli(l.wallMs).atZone(zone))} ${if (l.tx) '>' else '<'} ${l.text}"

        /** 导出成文本：头两行注释（导出时间、App 版本、仪表），之后一行一条 */
        fun export(lines: List<LogLine>, zone: ZoneId, header: List<String> = emptyList()): String = buildString {
            append("; S3-Gate 协议日志。格式：时间 方向 文本；> 手机 → 仪表，< 仪表 → 手机\n")
            append("; 用 tools/preview.sh --replay <本文件> <表盘名> 在电脑上渲染仪表画面\n")
            header.forEach { append("; ").append(it).append('\n') }
            lines.forEach { append(line(it, zone)).append('\n') }
        }
    }
}
