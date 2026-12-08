package io.github.pathgao.s3gate.gate

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import io.github.pathgao.s3gate.core.gate.proto.Mode
import org.json.JSONObject

/**
 * 一个表盘：模式、序号（同固件 registry.c 表顺序，#SD 用它）、固件里的名字、配色套数、是不是侧页，
 * 编号（C01、M14、B03）、中文描述、系列内顺序（tools/dial_codes.json，export_dials.sh 并进 dials.json），
 * 类（选择页分类）、是不是 Beta（上面还有项目没有数据来源，[betaWhy] 写缺什么；仪表默认不显示）、是不是隐藏（并进别的表盘）
 */
data class DialInfo(val mode: Mode, val index: Int, val name: String, val palettes: Int, val side: Boolean,
                    val code: String? = null, val desc: String? = null, val order: Int = Int.MAX_VALUE,
                    val group: String? = null, val beta: Boolean = false, val betaWhy: String? = null, val hidden: Boolean = false)

/**
 * 打包在 App 里的表盘清单和预览图（设计文档 S5）。由固件仓库的 tools/export_dials.sh 生成到
 * assets/dials/：dials.json + <模式>_<序号>_p<配色>.png（240×240）。换了固件的表盘要重新导出。
 */
object DialCatalog {
    @Volatile private var all: List<DialInfo> = emptyList()
    private lateinit var ctx: Context
    private val cache = HashMap<String, Bitmap?>()

    fun init(c: Context) {
        if (::ctx.isInitialized) return
        ctx = c.applicationContext
        all = runCatching { parse(ctx.assets.open("dials/dials.json").bufferedReader().readText()) }.getOrDefault(emptyList())
    }

    val dials: List<DialInfo> get() = all

    /** 一个模式里能用 #SD 选的表盘（侧页不算，固件也拒绝），按编号排（和仪表菜单翻页顺序一致） */
    fun of(m: Mode) = all.filter { it.mode == m && !it.side }.sortedWith(compareBy({ it.order }, { it.index }))

    fun find(m: Mode, index: Int) = all.firstOrNull { it.mode == m && it.index == index }

    /** 表盘管理能放进列表的：主表盘和侧页（隐藏的不算），按编号 */
    fun listable(m: Mode) = all.filter { it.mode == m && !it.hidden }.sortedWith(compareBy({ it.order }, { it.index }))

    /** 预览图；没有返回 null。小图，进程内缓存 */
    @Synchronized
    fun preview(d: DialInfo, palette: Int): Bitmap? {
        val p = palette.coerceIn(0, d.palettes - 1)
        val key = "${d.mode.code}_${d.index}_p$p.png"
        return cache.getOrPut(key) { runCatching { ctx.assets.open("dials/$key").use(BitmapFactory::decodeStream) }.getOrNull() }
    }

    fun parse(json: String): List<DialInfo> {
        val a = JSONObject(json).getJSONArray("dials")
        return (0 until a.length()).mapNotNull { i ->
            val o = a.getJSONObject(i)
            val m = Mode.of(o.getInt("mode")) ?: return@mapNotNull null
            DialInfo(m, o.getInt("index"), o.getString("name"), o.optInt("palettes", 1).coerceAtLeast(1), o.optBoolean("side", false),
                o.optString("code").ifEmpty { null }, o.optString("desc").ifEmpty { null }, o.optInt("order", Int.MAX_VALUE),
                o.optString("group").ifEmpty { null }, o.optBoolean("beta", false), o.optString("beta_why").ifEmpty { null }, o.optBoolean("hidden", false))
        }
    }
}
