package io.github.pathgao.s3gate.core.phone

import io.github.pathgao.s3gate.core.gate.proto.MotoNav

/** 一条手机通知（NotificationListenerService 取出来的） */
data class PhoneNote(val pkg: String, val title: String?, val text: String?, val t: Long, val silent: Boolean = false)

/** 转发一条：先画栏 12 标题、13 正文，再发 `#SN` */
data class NoteOut(val id: Int, val app: MotoNav.NoteApp, val title: String, val body: String?, val muted: Boolean) {
    val msg get() = MotoNav.note(id, app, muted)
}

/**
 * 通知转发规则（设计文档 5.3、C12）：
 * - 只转用户勾选的 App
 * - 每条取标题、正文前 60 字（正文仪表最多两行）
 * - 同一个 App 3 秒内最多 1 条
 * - 导航中离路口 < 200 米不发（丢掉，不攒：过了路口再弹已经过时）
 * - 编号 1–255 循环
 */
class NotifyRules(private val minGapMs: Long = 3_000, private val turnQuietM: Int = 200) {
    private val lastAt = HashMap<String, Long>()
    private var id = 0

    /** 为什么没发（给界面和日志）；发了是 null */
    var lastReason: String? = null; private set

    fun offer(n: PhoneNote, allowed: Set<String>, nextTurnM: Int?): NoteOut? {
        lastReason = when {
            n.pkg !in allowed -> "没勾选"
            n.title.isNullOrBlank() && n.text.isNullOrBlank() -> "没有内容"
            lastAt[n.pkg]?.let { n.t - it < minGapMs } == true -> "同一个 App 3 秒内只发 1 条"
            nextTurnM != null && nextTurnM < turnQuietM -> "导航中快到路口"
            else -> null
        }
        if (lastReason != null) return null
        lastAt[n.pkg] = n.t
        id = id % 255 + 1
        val title = (n.title?.trim().takeUnless { it.isNullOrEmpty() } ?: appOf(n.pkg).label).take(TITLE_MAX)
        val body = n.text?.replace(Regex("\\s+"), " ")?.trim()?.take(BODY_MAX)?.takeIf { it.isNotEmpty() }
        return NoteOut(id, appOf(n.pkg), title, body, n.silent)
    }

    companion object {
        const val TITLE_MAX = 20
        const val BODY_MAX = 60

        /** 包名 → `#SN` 的 App 代码 */
        fun appOf(pkg: String): MotoNav.NoteApp = when (pkg) {
            "com.tencent.mm" -> MotoNav.NoteApp.WECHAT
            "com.tencent.mobileqq", "com.tencent.tim" -> MotoNav.NoteApp.QQ
            "com.android.mms", "com.google.android.apps.messaging", "com.samsung.android.messaging", "com.android.messaging" -> MotoNav.NoteApp.SMS
            "com.alibaba.android.rimet" -> MotoNav.NoteApp.DINGTALK
            "com.android.calendar", "com.google.android.calendar", "com.samsung.android.calendar" -> MotoNav.NoteApp.CALENDAR
            else -> if (pkg.contains("calendar")) MotoNav.NoteApp.CALENDAR else if (pkg.contains("mms") || pkg.contains("messaging")) MotoNav.NoteApp.SMS else MotoNav.NoteApp.OTHER
        }

        /** 正文断成最多两行（仪表栏 13 最多 2 行，最宽 360 px）。[fits] 判断一行放不放得下（手机按字号量） */
        fun twoLines(body: String, fits: (String) -> Boolean): String {
            if (fits(body)) return body
            var cut = body.length
            while (cut > 1 && !fits(body.substring(0, cut))) cut--
            val rest = body.substring(cut)
            if (fits(rest)) return body.substring(0, cut) + "\n" + rest
            var r = rest
            while (r.isNotEmpty() && !fits("$r…")) r = r.dropLast(1)
            return body.substring(0, cut) + "\n" + r + "…"
        }
    }
}
