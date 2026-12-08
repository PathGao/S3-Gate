package io.github.pathgao.s3gate.ride

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import android.os.PowerManager
import io.github.pathgao.s3gate.MainActivity

/**
 * 记录中的前台服务，类型 location（设计文档 4.2：导航或记录时加 location）。只负责保活和唤醒锁，记录本身在 [RideHub]。
 * 在用户点「开始记录」时从前台启动（Android 14 起 location 类型的前台服务只能这样起）。
 */
class RideService : Service() {
    private var wake: PowerManager.WakeLock? = null

    override fun onCreate() {
        super.onCreate()
        val nm = getSystemService(NotificationManager::class.java)
        nm.createNotificationChannel(NotificationChannel(CHANNEL, "记录", NotificationManager.IMPORTANCE_LOW))
        val open = PendingIntent.getActivity(this, 0, Intent(this, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE)
        val n = Notification.Builder(this, CHANNEL).setSmallIcon(io.github.pathgao.s3gate.R.drawable.ic_stat_s3gate)
            .setContentTitle("S3-Gate").setContentText("正在记录行程").setContentIntent(open).setOngoing(true).build()
        runCatching {
            if (Build.VERSION.SDK_INT >= 29) startForeground(ID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION) else startForeground(ID, n)
        }.onFailure { stopSelf(); return }
        wake = getSystemService(PowerManager::class.java).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "s3gate:ride").also { it.acquire(12 * 3600_000L) }
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int) = START_NOT_STICKY

    override fun onDestroy() {
        wake?.let { if (it.isHeld) it.release() }
        super.onDestroy()
    }

    override fun onBind(intent: Intent?): IBinder? = null

    companion object {
        private const val CHANNEL = "ride"
        private const val ID = 2
        fun start(c: Context) { runCatching { c.startForegroundService(Intent(c, RideService::class.java)) } }
        fun stop(c: Context) { c.stopService(Intent(c, RideService::class.java)) }
    }
}
