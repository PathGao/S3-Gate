package io.github.pathgao.s3gate.flavor

import android.content.Context
import androidx.compose.runtime.Composable
import io.github.pathgao.s3gate.ui.Nav
import io.github.pathgao.s3gate.ui.Page

/** 公开版：没有版本扩展，全是空的。个人版的同名对象在 src/personal */
object Flavor {
    fun init(ctx: Context) {}
    fun start() {}
    fun stop() {}
    /** BLE 通知：归扩展处理就返回 true，不再当文字解析 */
    fun onNotify(value: ByteArray): Boolean = false
    /** 「仪表」页末尾多出的行 */
    @Composable fun DeviceRows(nav: Nav) {}
    @Composable fun DebugScreen(nav: Nav) {}
    /** 调试用 intent extra `page` 里扩展认的页名 */
    fun page(name: String?): Page? = null
}
