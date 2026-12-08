package io.github.pathgao.s3gate.phone

import android.Manifest
import android.annotation.SuppressLint
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.net.Uri
import android.provider.ContactsContract
import android.telecom.TelecomManager
import android.telephony.TelephonyManager

/**
 * 来电（协议 2.8）：响铃发 `#i,1,号码` + 栏 2 来电人；接通、挂断发 `#i,0`。仪表上按住 0.2 秒（`T,A`）→ [answer]。
 * 号码要 READ_PHONE_STATE + READ_CALL_LOG，名字要 READ_CONTACTS，接听要 ANSWER_PHONE_CALLS（缺哪个界面上写哪个）。
 * 用 PHONE_STATE 广播（App 进程活着时有效；连着仪表时前台服务 GateService 保活）
 */
class CallWatcher(private val ctx: Context, private val onRing: (number: String?, name: String?) -> Unit, private val onEnd: () -> Unit) {
    private var on = false
    private var ringing = false

    private val rx = object : BroadcastReceiver() {
        override fun onReceive(c: Context, i: Intent) {
            when (i.getStringExtra(TelephonyManager.EXTRA_STATE)) {
                TelephonyManager.EXTRA_STATE_RINGING -> {
                    @Suppress("DEPRECATION") val n = i.getStringExtra(TelephonyManager.EXTRA_INCOMING_NUMBER)
                    // 同一次响铃会来两条广播（有号码权限时第二条才带号码）
                    if (ringing && n == null) return
                    ringing = true
                    onRing(n, n?.let(::nameOf))
                }
                TelephonyManager.EXTRA_STATE_OFFHOOK, TelephonyManager.EXTRA_STATE_IDLE -> if (ringing) { ringing = false; onEnd() }
            }
        }
    }

    fun start() {
        if (on || !has(Manifest.permission.READ_PHONE_STATE)) return
        ctx.registerReceiver(rx, IntentFilter(TelephonyManager.ACTION_PHONE_STATE_CHANGED))
        on = true
    }

    fun stop() {
        if (!on) return
        runCatching { ctx.unregisterReceiver(rx) }
        on = false; ringing = false
    }

    /** 仪表请求接听。返回为什么没接（null = 接了） */
    @SuppressLint("MissingPermission")
    fun answer(): String? {
        if (!ringing) return "没有来电"
        if (!has(Manifest.permission.ANSWER_PHONE_CALLS)) return "没给「接听电话」权限"
        return runCatching { ctx.getSystemService(TelecomManager::class.java).acceptRingingCall(); null }.getOrElse { "接听失败：${it.message}" }
    }

    private fun nameOf(number: String): String? {
        if (!has(Manifest.permission.READ_CONTACTS)) return null
        return runCatching {
            ctx.contentResolver.query(Uri.withAppendedPath(ContactsContract.PhoneLookup.CONTENT_FILTER_URI, Uri.encode(number)),
                arrayOf(ContactsContract.PhoneLookup.DISPLAY_NAME), null, null, null)?.use { if (it.moveToFirst()) it.getString(0) else null }
        }.getOrNull()
    }

    private fun has(p: String) = ctx.checkSelfPermission(p) == PackageManager.PERMISSION_GRANTED
}
