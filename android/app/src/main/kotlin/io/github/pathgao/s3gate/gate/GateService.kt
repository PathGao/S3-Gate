package io.github.pathgao.s3gate.gate

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import io.github.pathgao.s3gate.MainActivity

/**
 * 前台服务，类型 connectedDevice：App 退到后台也保持和仪表的连接（设计文档 4.2、C2）。
 * 链路本身由 [GateHub] 持有，服务只负责保活和收「时区变了」的广播。
 */
class GateService : Service() {
    private val tz = object : BroadcastReceiver() {
        override fun onReceive(c: Context, i: Intent) { GateHub.onTimeZoneChanged() }
    }

    override fun onCreate() {
        super.onCreate()
        val nm = getSystemService(NotificationManager::class.java)
        nm.createNotificationChannel(NotificationChannel(CHANNEL, "仪表连接", NotificationManager.IMPORTANCE_LOW))
        val open = PendingIntent.getActivity(this, 0, Intent(this, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE)
        val n = Notification.Builder(this, CHANNEL).setSmallIcon(io.github.pathgao.s3gate.R.drawable.ic_stat_s3gate)
            .setContentTitle("S3-Gate").setContentText("保持和仪表的连接").setContentIntent(open).setOngoing(true).build()
        // 有定位权限时同时声明 location 类型：后台也能给仪表推 GPS（设计文档 C8、4.2）。系统不让（从后台重启时）就只保连接
        val loc = checkSelfPermission(android.Manifest.permission.ACCESS_FINE_LOCATION) == android.content.pm.PackageManager.PERMISSION_GRANTED
        if (Build.VERSION.SDK_INT >= 29) {
            val dev = ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE
            runCatching { startForeground(ID, n, if (loc) dev or ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION else dev) }
                .onFailure { startForeground(ID, n, dev) }
        } else startForeground(ID, n)
        registerReceiver(tz, IntentFilter(Intent.ACTION_TIMEZONE_CHANGED))
        GateHub.startBle()
        // devlink 中转跟着这个服务跑（docs/devlink.md），「开发调试」没打开时它什么都不做
        io.github.pathgao.s3gate.devlink.DevlinkHub.start()
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int) = START_STICKY

    override fun onDestroy() {
        unregisterReceiver(tz)
        io.github.pathgao.s3gate.devlink.DevlinkHub.stop()
        GateHub.stopBle()
        super.onDestroy()
    }

    override fun onBind(intent: Intent?): IBinder? = null

    companion object {
        private const val CHANNEL = "gate"
        private const val ID = 1

        fun start(c: Context) {
            if (!GateHub.canConnect()) return
            runCatching { c.startForegroundService(Intent(c, GateService::class.java)) }
        }

        fun stop(c: Context) { c.stopService(Intent(c, GateService::class.java)) }
    }
}
