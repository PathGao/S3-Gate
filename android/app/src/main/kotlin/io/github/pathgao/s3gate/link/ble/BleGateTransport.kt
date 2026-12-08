package io.github.pathgao.s3gate.link.ble

import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.Build
import android.os.SystemClock
import io.github.pathgao.s3gate.core.devlink.Devlink
import io.github.pathgao.s3gate.core.gate.link.TransportEvent
import io.github.pathgao.s3gate.devlink.DevlinkHub
import io.github.pathgao.s3gate.gate.GatePort
import io.github.pathgao.s3gate.gate.GateTransport
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import java.util.UUID

/**
 * 到仪表的 BLE 链路（Nordic UART Service，MotoNav 协议第 1 节）。从 OpenRide 的 BleTransport 改来：
 * UUID 换成 NUS；不做 BLE 配对（ARCHITECTURE「蓝牙」），所以去掉了绑定广播；事件交给 [GatePort]。
 * 本类和 [port] 只在 [dispatcher]（单并发，和 GateHub 同一个）里读写，GATT 回调只把事件投进去。
 *
 * 顺序：connectGatt → MTU 517 → 2M PHY → 发现服务 → 写 TX 的 CCCD → SUBSCRIBED。
 * 第一次直连，断开或连不上以后用 autoConnect 重连，第一次重试等 1 秒、再失败 5 秒（[LinkPolicy]，B9）。
 * 连接优先级只在发 'M' 大块数据时用 HIGH，发完 2 秒回 BALANCED（[LinkPolicy]，B7）。
 */
@SuppressLint("MissingPermission")  // 调用方（GateService）保证 BLUETOOTH_CONNECT 已授权
class BleGateTransport(
    private val ctx: Context,
    private val address: String,
    private val port: GatePort,
    dispatcher: CoroutineDispatcher,
) : GateTransport {
    private val scope = CoroutineScope(SupervisorJob() + dispatcher)
    private val queue = GattQueue()
    private var gatt: BluetoothGatt? = null
    private var rx: BluetoothGattCharacteristic? = null
    private var pump: Job? = null
    private var connectJob: Job? = null
    private var priorityJob: Job? = null
    private var stopped = false
    private val policy = LinkPolicy()

    private val receiver = object : BroadcastReceiver() {
        override fun onReceive(c: Context, i: Intent) {
            if (i.action != BluetoothAdapter.ACTION_STATE_CHANGED) return
            scope.launch {
                when (i.getIntExtra(BluetoothAdapter.EXTRA_STATE, -1)) {
                    BluetoothAdapter.STATE_OFF -> { connectJob?.cancel(); closeGatt(); port.onTransport(TransportEvent.DISCONNECTED) }
                    BluetoothAdapter.STATE_ON -> { policy.restart(); scheduleConnect() }
                }
            }
        }
    }

    override fun start() {
        ctx.registerReceiver(receiver, IntentFilter(BluetoothAdapter.ACTION_STATE_CHANGED))
        scope.launch { scheduleConnect() }
    }

    override fun stop() {
        stopped = true
        runCatching { ctx.unregisterReceiver(receiver) }
        scope.launch { gatt?.disconnect(); closeGatt() }.invokeOnCompletion { scope.cancel() }
    }

    override fun kick() { scope.launch { startPump() } }

    private fun scheduleConnect() {
        if (stopped) return
        connectJob?.cancel()
        val (delayMs, auto) = policy.nextConnect()
        connectJob = scope.launch {
            delay(delayMs)
            closeGatt()
            val adapter = ctx.getSystemService(BluetoothManager::class.java)?.adapter
            if (adapter == null || !adapter.isEnabled) return@launch  // 等蓝牙打开的广播
            port.onTransport(TransportEvent.CONNECTING)
            gatt = adapter.getRemoteDevice(address).connectGatt(ctx, auto, callback, BluetoothDevice.TRANSPORT_LE)
        }
    }

    private fun closeGatt() {
        pump?.cancel(); priorityJob?.cancel(); policy.onDisconnected(); gatt?.close(); gatt = null; rx = null
    }

    /** 写之前：要发大块数据就切 HIGH，并起一个定时查，发完 2 秒切回 BALANCED */
    private fun priorityFor(g: BluetoothGatt, bytes: ByteArray) {
        if (!policy.onWrite(bytes, SystemClock.elapsedRealtime())) return
        g.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_HIGH)
        priorityJob?.cancel()
        priorityJob = scope.launch {
            while (true) {
                delay(500)
                if (policy.dropDue(SystemClock.elapsedRealtime())) {
                    if (gatt === g) g.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_BALANCED)
                    break
                }
            }
        }
    }

    private suspend fun setup() {
        val g = gatt ?: return
        io.github.pathgao.s3gate.gate.GateHub.mtu = 23
        // 超时的操作的回调可能晚到，会被当成下一个操作的结果，所以超时一律断开。MTU 协商被拒不算错，留在 23
        if (queue.run { if (g.requestMtu(517)) GattQueue.STARTED else FAILED } == GattQueue.TIMEOUT) return fail()
        g.setPreferredPhy(BluetoothDevice.PHY_LE_2M_MASK, BluetoothDevice.PHY_LE_2M_MASK, BluetoothDevice.PHY_OPTION_NO_PREFERRED)
        if (queue.run { if (g.discoverServices()) GattQueue.STARTED else FAILED } != 0) return fail()
        val svc = g.getService(SERVICE) ?: return fail()
        rx = svc.getCharacteristic(RX)
        val tx = svc.getCharacteristic(TX) ?: return fail()
        g.setCharacteristicNotification(tx, true)
        val cccd = tx.getDescriptor(CCCD) ?: return fail()
        // 超时也继续（MotoNav 协议 1.1「1.5 秒无回音也继续」）：仪表的 U,1 本身就证明订阅成功
        when (queue.run { writeDescriptor(g, cccd, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE) }) {
            BluetoothGatt.GATT_SUCCESS, GattQueue.TIMEOUT -> { policy.onSubscribed(); port.onTransport(TransportEvent.SUBSCRIBED); startPump() }
            else -> fail()
        }
    }

    private fun fail() { gatt?.disconnect() }

    /** 一条消息一次写，Write Without Response（MotoNav 协议 1.3） */
    private fun startPump() {
        if (pump?.isActive == true || rx == null) return
        pump = scope.launch {
            while (true) {
                val g = gatt; val c = rx
                if (g == null || c == null) break
                val bytes = port.nextWrite() ?: break
                priorityFor(g, bytes)
                if (queue.run { write(g, c, bytes, BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE) } != BluetoothGatt.GATT_SUCCESS) { fail(); break }
            }
        }
    }

    /**
     * 通知分流（docs/devlink.md 第 1 节）：首字节 0x01 是 devlink 帧，原样交给中转，不进文字解析、不记协议日志；
     * 其余照旧按 UTF-8 文字交给会话
     */
    private fun deliver(value: ByteArray) {
        if (Devlink.isFrame(value)) DevlinkHub.up(value)
        else scope.launch { port.onNotify(String(value, Charsets.UTF_8)) }
    }

    private val callback = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) {
            scope.launch {
                if (g != gatt) return@launch
                if (newState == BluetoothProfile.STATE_CONNECTED) {
                    setup()   // 优先级用系统默认（BALANCED），有大块数据要发时再切 HIGH
                } else {
                    // status 133 等错误也走这里：close 掉，用 autoConnect 重连（第一次等 1 秒）
                    closeGatt()
                    port.onTransport(TransportEvent.DISCONNECTED)
                    scheduleConnect()
                }
            }
        }

        override fun onMtuChanged(g: BluetoothGatt, mtu: Int, status: Int) {
            // 'B' 'M' 分片按协商到的 MTU 切（B5）
            io.github.pathgao.s3gate.gate.GateHub.mtu = if (status == BluetoothGatt.GATT_SUCCESS) mtu else 23
            queue.complete(status)
        }
        override fun onServicesDiscovered(g: BluetoothGatt, status: Int) = queue.complete(status)
        override fun onDescriptorWrite(g: BluetoothGatt, d: BluetoothGattDescriptor, status: Int) = queue.complete(status)
        override fun onCharacteristicWrite(g: BluetoothGatt, c: BluetoothGattCharacteristic, status: Int) = queue.complete(status)

        override fun onCharacteristicChanged(g: BluetoothGatt, c: BluetoothGattCharacteristic, value: ByteArray) {
            if (c.uuid == TX) deliver(value)
        }

        @Deprecated("API 32 及以下")
        override fun onCharacteristicChanged(g: BluetoothGatt, c: BluetoothGattCharacteristic) {
            if (Build.VERSION.SDK_INT < 33 && c.uuid == TX) {
                @Suppress("DEPRECATION") val v = c.value.copyOf()
                deliver(v)
            }
        }
    }

    companion object {
        /** Nordic UART Service（MotoNav 协议 1.3） */
        val SERVICE: UUID = UUID.fromString("6e400001-b5a3-f393-e0a9-e50e24dcca9e")
        val RX: UUID = UUID.fromString("6e400002-b5a3-f393-e0a9-e50e24dcca9e")
        val TX: UUID = UUID.fromString("6e400003-b5a3-f393-e0a9-e50e24dcca9e")
        val CCCD: UUID = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")
        const val FAILED = -2

        @SuppressLint("MissingPermission")
        fun write(g: BluetoothGatt, c: BluetoothGattCharacteristic, v: ByteArray, type: Int): Int =
            if (Build.VERSION.SDK_INT >= 33) g.writeCharacteristic(c, v, type)
            else @Suppress("DEPRECATION") run { c.writeType = type; c.value = v; if (g.writeCharacteristic(c)) GattQueue.STARTED else FAILED }

        @SuppressLint("MissingPermission")
        fun writeDescriptor(g: BluetoothGatt, d: BluetoothGattDescriptor, v: ByteArray): Int =
            if (Build.VERSION.SDK_INT >= 33) g.writeDescriptor(d, v)
            else @Suppress("DEPRECATION") run { d.value = v; if (g.writeDescriptor(d)) GattQueue.STARTED else FAILED }
    }
}
