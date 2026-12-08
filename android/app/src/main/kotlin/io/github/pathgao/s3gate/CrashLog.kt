package io.github.pathgao.s3gate

import android.content.Context
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import java.io.File
import java.io.PrintWriter
import java.io.StringWriter
import java.time.Instant
import java.time.ZoneId
import java.time.format.DateTimeFormatter

/**
 * 闪退记录（G11）：App 崩溃时把最后一次的堆栈写进本机 files/crash_last.txt，下次打开在首页顶上显示一行（只在首页，V14）。
 * 首页点「知道了」只是不再在首页提示（记进 crash_seen.txt），记录留在「关于与诊断」，在那里才能删。
 * 只存在手机里，不上传、不联网；只留最后一次（新的覆盖旧的）。写完交给系统原来的处理（照常弹「已停止运行」、结束进程）
 */
object CrashLog {
    private const val FILE = "crash_last.txt"
    private val _last = MutableStateFlow<String?>(null)
    /** 上次闪退的记录，没有是 null */
    val last: StateFlow<String?> = _last.asStateFlow()
    private val _seen = MutableStateFlow(false)
    /** 这一条首页已经点过「知道了」 */
    val seen: StateFlow<Boolean> = _seen.asStateFlow()
    private const val SEEN = "crash_seen.txt"
    private var dir: File? = null

    fun install(c: Context) {
        if (dir != null) return
        val d = c.applicationContext.filesDir
        dir = d
        _last.value = runCatching { File(d, FILE).takeIf { it.exists() }?.readText() }.getOrNull()
        _seen.value = _last.value?.let { l -> runCatching { File(d, SEEN).takeIf { it.exists() }?.readText() == stamp(l) }.getOrDefault(false) } ?: false
        val prev = Thread.getDefaultUncaughtExceptionHandler()
        Thread.setDefaultUncaughtExceptionHandler { th, e ->
            runCatching { File(d, FILE).writeText(format(System.currentTimeMillis(), th.name, e, BuildConfig.VERSION_NAME)) }
            prev?.uncaughtException(th, e)
        }
    }

    /** 首页「知道了」：首页不再提示这一条，记录还在 */
    fun dismiss() {
        val l = _last.value ?: return
        dir?.let { runCatching { File(it, SEEN).writeText(stamp(l)) } }
        _seen.value = true
    }

    /** 关于与诊断里「删除记录」 */
    fun clear() {
        dir?.let { runCatching { File(it, FILE).delete(); File(it, SEEN).delete() } }
        _last.value = null
        _seen.value = false
    }

    /** 一条记录的标识：第一行（时间、版本、线程） */
    fun stamp(log: String) = log.lineSequence().firstOrNull().orEmpty()

    /** 记录的样子：时间、版本、线程，然后整段堆栈（含 cause）。最长 16 KB */
    fun format(atMs: Long, thread: String, e: Throwable, version: String): String {
        val sw = StringWriter()
        e.printStackTrace(PrintWriter(sw))
        val time = DateTimeFormatter.ofPattern("yyyy-MM-dd HH:mm:ss").format(Instant.ofEpochMilli(atMs).atZone(ZoneId.systemDefault()))
        return "$time · 版本 $version · 线程 $thread\n$sw".take(16 * 1024)
    }

    /** 首页那条提示的第一行：异常类名和消息 */
    fun headline(log: String): String = log.lineSequence().drop(1).firstOrNull()?.trim()?.take(120) ?: "未知错误"
}
