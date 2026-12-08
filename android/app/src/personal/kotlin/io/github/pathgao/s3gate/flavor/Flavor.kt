package io.github.pathgao.s3gate.flavor

import android.content.Context
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import io.github.pathgao.s3gate.core.devlink.Devlink
import io.github.pathgao.s3gate.devlink.DevlinkHub
import io.github.pathgao.s3gate.ui.DevlinkScreen
import io.github.pathgao.s3gate.ui.Nav
import io.github.pathgao.s3gate.ui.OrIcons
import io.github.pathgao.s3gate.ui.Page
import io.github.pathgao.s3gate.ui.components.ListRow
import io.github.pathgao.s3gate.ui.components.RowValue

/** 个人版：devlink 现场调试回传（docs/devlink.md）。公开版的同名对象在 src/public，全是空的 */
object Flavor {
    fun init(ctx: Context) = DevlinkHub.init(ctx)
    /** devlink 中转跟着前台服务跑，「开发调试」没打开时它什么都不做 */
    fun start() = DevlinkHub.start()
    fun stop() = DevlinkHub.stop()
    /** 首字节 0x01 是 devlink 帧（协议第 1 节）：原样交给中转 */
    fun onNotify(value: ByteArray): Boolean {
        if (!Devlink.isFrame(value)) return false
        DevlinkHub.up(value)
        return true
    }
    @Composable fun DeviceRows(nav: Nav) {
        val dl by DevlinkHub.config.collectAsStateWithLifecycle()
        ListRow("开发调试", icon = OrIcons.Code, subtitle = "调试数据转到服务器，命令转给仪表", onClick = { nav.open(Page.Debug) }) {
            RowValue(if (dl.enabled) "开" else "关")
        }
    }
    @Composable fun DebugScreen(nav: Nav) = DevlinkScreen(nav)
    fun page(name: String?): Page? = if (name == "devlink") Page.Debug else null
}
