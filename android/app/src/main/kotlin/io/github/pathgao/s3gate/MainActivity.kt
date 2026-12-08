package io.github.pathgao.s3gate

import android.os.Bundle
import androidx.lifecycle.lifecycleScope
import kotlinx.coroutines.launch
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import io.github.pathgao.s3gate.gate.GateHub
import io.github.pathgao.s3gate.ui.AppRoot
import io.github.pathgao.s3gate.ui.DebugStart
import io.github.pathgao.s3gate.ui.GateTheme
import io.github.pathgao.s3gate.ui.Nav

/** 唯一的 Activity。界面结构见 docs/phone-app-design.md 3.1 */
class MainActivity : ComponentActivity() {
    private val nav = Nav()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        GateHub.init(this)
        GateHub.resume()
        // 「退出」：关掉界面，从最近任务里也拿掉
        lifecycleScope.launch { GateHub.quitting.collect { finishAndRemoveTask() } }
        io.github.pathgao.s3gate.nav.RoutePlanHub.init(this)
        enableEdgeToEdge()
        if (savedInstanceState == null) { DebugStart.apply(intent, nav); shared(intent) }
        setContent { GateTheme { AppRoot(nav) } }
    }

    override fun onNewIntent(intent: android.content.Intent) {
        super.onNewIntent(intent)
        DebugStart.apply(intent, nav)
        shared(intent)
    }

    /** G16：高德 App「分享」→ 本 App（文字里带分享链接）：读出起终点，进选路页 */
    private fun shared(i: android.content.Intent?) {
        if (i?.action != android.content.Intent.ACTION_SEND) return
        val t = i.getStringExtra(android.content.Intent.EXTRA_TEXT) ?: return
        io.github.pathgao.s3gate.nav.RoutePlanHub.importShare(t)
        nav.go(io.github.pathgao.s3gate.ui.Tab.ROUTES)
        nav.open(io.github.pathgao.s3gate.ui.Page.RoutePlan)
    }

    // 前台时订阅仪表实时数据（设计文档 6.3 #SU）
    override fun onStart() { super.onStart(); io.github.pathgao.s3gate.ride.RideHub.setForeground(true) }
    override fun onStop() { io.github.pathgao.s3gate.ride.RideHub.setForeground(false); super.onStop() }
}
