package io.github.pathgao.s3gate.phone

import android.app.Notification
import android.content.ComponentName
import android.content.Context
import android.provider.Settings
import android.service.notification.NotificationListenerService
import android.service.notification.StatusBarNotification
import io.github.pathgao.s3gate.core.phone.PhoneNote
import io.github.pathgao.s3gate.gate.GateHub

/**
 * 通知转发（设计文档 5.3）：系统里打开「通知使用权」后绑定。只取标题、正文交给 [PhoneHub]，转不转由 NotifyRules 和用户勾选决定。
 * 常驻通知、分组摘要、本 App 自己的通知不转。音乐控制（MediaSession）也靠这个授权
 */
class NoteListener : NotificationListenerService() {
    override fun onNotificationPosted(sbn: StatusBarNotification) {
        val n = sbn.notification ?: return
        if (sbn.packageName == packageName || sbn.isOngoing || n.flags and Notification.FLAG_GROUP_SUMMARY != 0) return
        val ex = n.extras ?: return
        val title = ex.getCharSequence(Notification.EXTRA_TITLE)?.toString()
        val text = (ex.getCharSequence(Notification.EXTRA_BIG_TEXT) ?: ex.getCharSequence(Notification.EXTRA_TEXT))?.toString()
        // 渠道静音的通知（importance 低）仪表也不响
        val silent = runCatching { currentRanking.let { r -> val rk = Ranking(); r.getRanking(sbn.key, rk) && rk.importance < android.app.NotificationManager.IMPORTANCE_DEFAULT } }.getOrDefault(false)
        PhoneHub.onNote(PhoneNote(sbn.packageName, title, text, GateHub.now(), silent))
    }

    override fun onListenerConnected() { PhoneHub.listenerChanged() }
    override fun onListenerDisconnected() { PhoneHub.listenerChanged() }

    companion object {
        fun granted(ctx: Context): Boolean {
            val s = Settings.Secure.getString(ctx.contentResolver, "enabled_notification_listeners") ?: return false
            val me = ComponentName(ctx, NoteListener::class.java)
            return s.split(':').any { ComponentName.unflattenFromString(it) == me }
        }
    }
}
