package io.github.pathgao.s3gate.ride

import android.Manifest
import android.annotation.SuppressLint
import android.bluetooth.BluetoothManager
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import android.os.ParcelUuid
import io.github.pathgao.s3gate.core.gate.proto.SensorKind
import io.github.pathgao.s3gate.gate.DebugGate
import io.github.pathgao.s3gate.gate.GateHub
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow

/** 扫到的一个传感器广播 */
data class FoundSensor(val kind: SensorKind, val mac: String, val name: String?, val rssi: Int)

/**
 * S6 扫描传感器给用户选（设计文档 4.4：照 OpenRide BleSensorRecorder 读广播和名字，只扫描不连接）。
 * 按服务 UUID 过滤：速度踏频 0x1816、心率 0x180D、功率 0x1818。连着假仪表时列假仪表附近的传感器（模拟器没有蓝牙）。
 */
object SensorScan {
    private val _found = MutableStateFlow<List<FoundSensor>>(emptyList())
    val found: StateFlow<List<FoundSensor>> = _found.asStateFlow()
    private var cb: ScanCallback? = null
    private var ctx: Context? = null

    fun uuid(k: SensorKind): ParcelUuid? = when (k) {
        SensorKind.CSC -> "1816"; SensorKind.HR -> "180D"; SensorKind.PWR -> "1818"; else -> null
    }?.let { ParcelUuid.fromString("0000$it-0000-1000-8000-00805F9B34FB") }

    fun canScan(c: Context) = if (Build.VERSION.SDK_INT >= 31) c.checkSelfPermission(Manifest.permission.BLUETOOTH_SCAN) == PackageManager.PERMISSION_GRANTED
        else c.checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED

    fun permissions(): Array<String> = if (Build.VERSION.SDK_INT >= 31) arrayOf(Manifest.permission.BLUETOOTH_SCAN) else arrayOf(Manifest.permission.ACCESS_FINE_LOCATION)

    /** 开始扫这一类；返回 null 表示开始了，否则是原因 */
    @SuppressLint("MissingPermission")
    fun start(c: Context, kind: SensorKind): String? {
        stop()
        _found.value = emptyList()
        if (GateHub.fake.value) { _found.value = DebugGate.fakeSensors().filter { it.kind == kind }; return null }
        val u = uuid(kind) ?: return "这一类这一版还不能绑定"
        if (!canScan(c)) return "没有「附近的设备」权限"
        val sc = c.getSystemService(BluetoothManager::class.java)?.adapter?.takeIf { it.isEnabled }?.bluetoothLeScanner ?: return "蓝牙没开"
        val call = object : ScanCallback() {
            override fun onScanResult(type: Int, r: ScanResult) {
                val mac = r.device.address.uppercase()
                val name = r.scanRecord?.deviceName
                val list = _found.value.filterNot { it.mac == mac } + FoundSensor(kind, mac, name, r.rssi)
                _found.value = list.sortedByDescending { it.rssi }
            }
        }
        ctx = c.applicationContext; cb = call
        sc.startScan(listOf(ScanFilter.Builder().setServiceUuid(u).build()), ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build(), call)
        return null
    }

    @SuppressLint("MissingPermission")
    fun stop() {
        val call = cb ?: return
        cb = null
        runCatching { ctx?.getSystemService(BluetoothManager::class.java)?.adapter?.bluetoothLeScanner?.stopScan(call) }
    }
}
