package io.github.pathgao.s3gate.ride

import android.Manifest
import android.annotation.SuppressLint
import android.content.Context
import android.content.pm.PackageManager
import android.hardware.Sensor
import android.hardware.SensorEvent
import android.hardware.SensorEventListener
import android.hardware.SensorManager
import android.location.GnssStatus
import android.location.Location
import android.location.LocationListener
import android.location.LocationManager
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import io.github.pathgao.s3gate.core.feed.Fix
import io.github.pathgao.s3gate.gate.GateHub
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.launch

/**
 * 手机定位和气压计（设计文档 4.2 的 PhoneFeeds，C8、BK1、BK4）。读数转到 [GateHub.dispatcher] 交给 [RideHub]。
 * 定位用 GPS_PROVIDER 1 Hz；海拔 API 34 起用 MSL（getMslAltitudeMeters），否则椭球高（free-climb 1.3）。
 * 定位监听是完整的 [LocationListener] 对象（API ≤ 29 只给 lambda 会 AbstractMethodError，OpenRide RecorderService 同样写法）。
 */
class PhoneFeeds(private val ctx: Context) {
    private val lm = ctx.getSystemService(LocationManager::class.java)
    private val sm = ctx.getSystemService(SensorManager::class.java)
    private val main = Handler(Looper.getMainLooper())
    private val hub = CoroutineScope(GateHub.dispatcher)
    @Volatile var running = false; private set
    @Volatile var hasBaro = false; private set
    @Volatile private var sats: Int? = null

    private val loc = object : LocationListener {
        override fun onLocationChanged(l: Location) { val f = fix(l); hub.launch { RideHub.onFix(f) } }
        override fun onProviderEnabled(provider: String) {}
        override fun onProviderDisabled(provider: String) {}
        @Deprecated("API ≤ 29 仍会回调")
        override fun onStatusChanged(provider: String?, status: Int, extras: Bundle?) {}
    }

    private val gnss = object : GnssStatus.Callback() {
        override fun onSatelliteStatusChanged(s: GnssStatus) { sats = (0 until s.satelliteCount).count { s.usedInFix(it) } }
    }

    private val baro = object : SensorEventListener {
        override fun onSensorChanged(e: SensorEvent) {
            val t = e.timestamp / 1_000_000; val p = e.values[0].toDouble()
            hub.launch { RideHub.onPressure(t, p) }
        }
        override fun onAccuracyChanged(s: Sensor?, a: Int) {}
    }

    fun granted() = ctx.checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED

    /** 可以在任何线程调；没有定位权限时什么都不做 */
    @SuppressLint("MissingPermission")
    fun start() = main.post {
        if (running || !granted()) return@post
        runCatching {
            lm.requestLocationUpdates(LocationManager.GPS_PROVIDER, 1_000L, 0f, loc, Looper.getMainLooper())
            lm.registerGnssStatusCallback(gnss, main)
        }.onFailure { return@post }
        val p = sm.getDefaultSensor(Sensor.TYPE_PRESSURE)
        hasBaro = p != null && sm.registerListener(baro, p, 1_000_000)
        running = true
    }

    fun stop() = main.post {
        if (!running) return@post
        runCatching { lm.removeUpdates(loc); lm.unregisterGnssStatusCallback(gnss) }
        sm.unregisterListener(baro)
        running = false; hasBaro = false
    }

    private fun fix(l: Location): Fix {
        val t = if (l.elapsedRealtimeNanos > 0) l.elapsedRealtimeNanos / 1_000_000 else SystemClock.elapsedRealtime()
        val alt = when {
            Build.VERSION.SDK_INT >= 34 && l.hasMslAltitude() -> l.mslAltitudeMeters
            l.hasAltitude() -> l.altitude
            else -> null
        }
        return Fix(t, l.time, l.latitude, l.longitude, alt,
            if (l.hasSpeed()) l.speed * 3.6 else null, if (l.hasBearing()) l.bearing.toDouble() else null,
            if (l.hasAccuracy()) l.accuracy.toDouble() else null, sats ?: l.extras?.getInt("satellites")?.takeIf { it > 0 })
    }
}
