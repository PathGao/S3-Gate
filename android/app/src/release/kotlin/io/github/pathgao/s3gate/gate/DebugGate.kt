package io.github.pathgao.s3gate.gate

import io.github.pathgao.s3gate.core.gate.proto.Mode
import kotlinx.coroutines.CoroutineDispatcher

/** release 包没有假仪表（debug 包里的同名对象才有） */
object DebugGate {
    const val available = false
    const val NAME = ""
    var legacy = false
    var ignoreMode = false
    fun transport(port: GatePort, dispatcher: CoroutineDispatcher): GateTransport? = null
    fun commitOnDevice(m: Mode, dial: Int, dispatcher: CoroutineDispatcher) {}
    fun fakeSensors(): List<io.github.pathgao.s3gate.ride.FoundSensor> = emptyList()
    fun tapPaletteOnDevice(m: Mode, index: Int, dispatcher: CoroutineDispatcher) {}
    fun tapOnDevice(t: String, dispatcher: CoroutineDispatcher) {}
    fun shown(): List<Pair<String, String>> = emptyList()
}
