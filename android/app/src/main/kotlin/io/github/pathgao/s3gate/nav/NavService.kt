package io.github.pathgao.s3gate.nav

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
import android.util.Log
import io.github.pathgao.s3gate.MainActivity

/**
 * 导航、巡航期间的前台服务 + CPU 唤醒锁（G9）。只导航不记录时以前没有唤醒锁：熄屏后 CPU 可能睡，
 * PhoneHub 每 100 ms 的距离推算、测速牌倒数就会断断续续，仪表上的距离一跳一跳。
 *
 * 耗电取舍：PARTIAL_WAKE_LOCK 只让 CPU 不睡，屏幕照常熄。导航时 GPS、蓝牙本来就一直在工作，CPU 本来就醒得很勤，
 * 多出来的是两次定位之间的空闲没法睡，估计每小时多耗 1–3% 电（估计，没实测）。导航结束、退出巡航立刻放掉；
 * 万一忘了放，锁 12 小时自己过期。记录时 [io.github.pathgao.s3gate.ride.RideService] 另有一把，两把互不影响。
 *
 * 类型优先 location（后台也能收定位）；没有定位权限时退到 connectedDevice；都不行就不起（只是没有唤醒锁，导航照常）
 */
class NavService : Service() {
    private var wake: PowerManager.WakeLock? = null

    override fun onCreate() {
        super.onCreate()
        val nm = getSystemService(NotificationManager::class.java)
        nm.createNotificationChannel(NotificationChannel(CHANNEL, "导航", NotificationManager.IMPORTANCE_LOW))
        val open = PendingIntent.getActivity(this, 0, Intent(this, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE)
        val n = Notification.Builder(this, CHANNEL).setSmallIcon(io.github.pathgao.s3gate.R.drawable.ic_stat_s3gate)
            .setContentTitle("S3-Gate").setContentText("导航中，保持计算不中断").setContentIntent(open).setOngoing(true).build()
        val ok = if (Build.VERSION.SDK_INT >= 29) {
            runCatching { startForeground(ID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION) }.isSuccess ||
                runCatching { startForeground(ID, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE) }.isSuccess
        } else runCatching { startForeground(ID, n) }.isSuccess
        if (!ok) { Log.i(TAG, "导航前台服务起不来（没有定位和蓝牙权限），这次不持唤醒锁"); stopSelf(); return }
        wake = getSystemService(PowerManager::class.java).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "s3gate:nav").also { it.acquire(12 * 3600_000L) }
        Log.i(TAG, "导航唤醒锁：拿到")
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int) = START_NOT_STICKY

    override fun onDestroy() {
        wake?.let { if (it.isHeld) { it.release(); Log.i(TAG, "导航唤醒锁：放掉") } }
        super.onDestroy()
    }

    override fun onBind(intent: Intent?): IBinder? = null

    companion object {
        private const val CHANNEL = "nav"
        private const val ID = 3
        private const val TAG = "S3GateNav"
        /** 先看权限：startForegroundService 之后起不了前台，老系统会直接崩，所以没权限就不起 */
        fun start(c: Context) {
            fun has(p: String) = c.checkSelfPermission(p) == android.content.pm.PackageManager.PERMISSION_GRANTED
            val can = Build.VERSION.SDK_INT < 31 || has(android.Manifest.permission.ACCESS_FINE_LOCATION) || has(android.Manifest.permission.BLUETOOTH_CONNECT)
            if (!can) { Log.i(TAG, "没有定位、蓝牙权限，导航不起前台服务（没有唤醒锁）"); return }
            runCatching { c.startForegroundService(Intent(c, NavService::class.java)) }
        }
        fun stop(c: Context) { c.stopService(Intent(c, NavService::class.java)) }
    }
}
