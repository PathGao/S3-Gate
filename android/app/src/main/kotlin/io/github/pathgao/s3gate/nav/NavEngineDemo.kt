package io.github.pathgao.s3gate.nav

import io.github.pathgao.s3gate.core.nav.NavEvent
import io.github.pathgao.s3gate.core.nav.NavSim
import io.github.pathgao.s3gate.gate.GateHub
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch

/**
 * 演示路线（core 的 [NavSim.demo]，杭州西湖东边约 3.2 km）：不要高德 Key、不要定位，模拟器上和没 Key 时验仪表导航页用。
 * 在 GateHub.dispatcher 上每秒走一步
 */
class NavEngineDemo(private val sink: NavSink, private val scope: CoroutineScope) {
    private var job: Job? = null
    private var sim: NavSim? = null

    /** G12：暂停 / 继续、换车速（km/h） */
    fun pause(on: Boolean) { sim?.paused = on }
    fun speed(kmh: Int) { sim?.speedMps = kmh / 3.6f }

    fun start(speedMps: Float = 10f) {
        stop()
        val sim = NavSim.demo(speedMps).also { this.sim = it }
        job = scope.launch {
            sink.event(sim.route(GateHub.now()))
            // 车速看档位高亮（V12），这里只写路程
            sink.status("演示路线：约 ${sim.lengthM / 100 / 10.0} km")
            while (isActive) {
                val evs = sim.step(GateHub.now())
                evs.forEach(sink::event)
                if (evs.isEmpty() || evs.any { it is NavEvent.Arrived }) break
                delay(1_000)
            }
        }
    }

    fun stop() { job?.cancel(); job = null }
}
