package io.github.pathgao.s3gate.gate

import android.annotation.SuppressLint
import android.app.Activity
import android.bluetooth.BluetoothDevice
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.companion.AssociationRequest
import android.companion.BluetoothLeDeviceFilter
import android.companion.CompanionDeviceManager
import android.content.Intent
import android.content.IntentSender
import android.os.Build
import android.os.ParcelUuid
import android.os.Parcelable
import io.github.pathgao.s3gate.link.ble.BleGateTransport
import java.util.regex.Pattern

/**
 * 找仪表：CompanionDeviceManager 关联（设计文档 3.3 S2）。系统弹框列出广播 NUS 服务、名字以 S3-Gate- 开头的设备，
 * 用户点选后经 Activity 结果拿到设备。App 不自己画扫描列表。
 */
object Cdm {
    /** 发起关联。[onPick] 拿到系统弹框的 IntentSender，调用方用 Activity 结果启动它；失败时 [onFail] 给一句原因 */
    fun associate(activity: Activity, onPick: (IntentSender) -> Unit, onFail: (String) -> Unit) {
        val cdm = activity.getSystemService(CompanionDeviceManager::class.java) ?: return onFail("这台手机不支持关联设备")
        val filter = BluetoothLeDeviceFilter.Builder()
            .setNamePattern(Pattern.compile("^S3-Gate-.*"))
            .setScanFilter(ScanFilter.Builder().setServiceUuid(ParcelUuid(BleGateTransport.SERVICE)).build())
            .build()
        val req = AssociationRequest.Builder().addDeviceFilter(filter).setSingleDevice(false).build()
        val cb = object : CompanionDeviceManager.Callback() {
            // API 33 起系统调 onAssociationPending，它的默认实现转给这里
            @Deprecated("API 33 起由 onAssociationPending 转来")
            override fun onDeviceFound(sender: IntentSender) = onPick(sender)
            override fun onFailure(error: CharSequence?) = onFail(error?.toString()?.takeIf { it.isNotBlank() } ?: "没找到仪表")
        }
        runCatching {
            if (Build.VERSION.SDK_INT >= 33) cdm.associate(req, activity.mainExecutor, cb)
            else @Suppress("DEPRECATION") cdm.associate(req, cb, null)
        }.onFailure { onFail(it.message ?: "没法发起关联") }
    }

    /** 从关联结果里取地址和名字。BLE 过滤器给的是 ScanResult，老系统可能给 BluetoothDevice */
    @SuppressLint("MissingPermission")
    fun picked(data: Intent?): BoundGate? {
        @Suppress("DEPRECATION") val x = data?.getParcelableExtra<Parcelable>(CompanionDeviceManager.EXTRA_DEVICE)
        return when (x) {
            is ScanResult -> BoundGate(x.device.address, x.scanRecord?.deviceName ?: runCatching { x.device.name }.getOrNull())
            is BluetoothDevice -> BoundGate(x.address, runCatching { x.name }.getOrNull())
            else -> null
        }
    }
}
