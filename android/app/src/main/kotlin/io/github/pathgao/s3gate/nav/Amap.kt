package io.github.pathgao.s3gate.nav

import android.content.Context
import com.amap.api.maps.MapsInitializer
import com.amap.api.navi.NaviSetting
import com.amap.api.services.core.LatLonPoint
import com.amap.api.services.core.ServiceSettings
import com.amap.api.services.help.Inputtips
import com.amap.api.services.help.InputtipsQuery
import io.github.pathgao.s3gate.BuildConfig
import io.github.pathgao.s3gate.core.nav.LatLon
import kotlinx.coroutines.suspendCancellableCoroutine
import kotlin.coroutines.resume

/**
 * 高德能不能用（B5）：要 local.properties 的 amap.key（编进清单），并且用户在 App 里同意过高德隐私说明（高德 SDK 合规要求，
 * 调任何高德接口前先 updatePrivacyShow/Agree，OpenRide 6.6 同样做法）。缺哪样界面就写哪样，不留点了没反应的按钮。
 */
object Amap {
    /** 没 Key 时给界面的话（B5.md 写了怎么申请） */
    const val NEED_KEY = "需要地图 Key：在 android/local.properties 填 amap.key（安卓 SDK Key）后重新编译，申请步骤见 android/docs/B5.md"

    val hasKey get() = BuildConfig.HAS_AMAP_KEY

    fun agreed(ctx: Context) = ctx.getSharedPreferences("amap", Context.MODE_PRIVATE).getBoolean("privacy", false)

    /** 用户在界面上点了同意 */
    fun agree(ctx: Context) {
        ctx.getSharedPreferences("amap", Context.MODE_PRIVATE).edit().putBoolean("privacy", true).apply()
        init(ctx)
    }

    private var inited = false

    /** 有 Key、同意过才调；调过一次就不再调 */
    fun init(ctx: Context): Boolean {
        if (!hasKey || !agreed(ctx)) return false
        if (inited) return true
        runCatching {
            MapsInitializer.updatePrivacyShow(ctx, true, true)
            MapsInitializer.updatePrivacyAgree(ctx, true)
            NaviSetting.updatePrivacyShow(ctx, true, true)
            NaviSetting.updatePrivacyAgree(ctx, true)
            ServiceSettings.updatePrivacyShow(ctx, true, true)
            ServiceSettings.updatePrivacyAgree(ctx, true)
        }.onFailure { return false }
        inited = true
        return true
    }

    fun ready(ctx: Context) = init(ctx)

    /** 输入提示搜索（高德搜索 SDK，GCJ-02）。[near] 是手机位置（GCJ-02），用来把附近的排前面 */
    suspend fun search(ctx: Context, keyword: String, near: LatLon?): Result<List<Place>> = suspendCancellableCoroutine { c ->
        if (!ready(ctx)) { c.resume(Result.failure(IllegalStateException(NEED_KEY))); return@suspendCancellableCoroutine }
        runCatching {
            val q = InputtipsQuery(keyword, "").apply { near?.let { location = LatLonPoint(it.lat, it.lon) } }
            Inputtips(ctx, q).apply {
                setInputtipsListener { tips, code ->
                    if (!c.isActive) return@setInputtipsListener
                    if (code != 1000) c.resume(Result.failure(io.github.pathgao.s3gate.core.route.SearchFailure(code)))
                    else c.resume(Result.success(tips.orEmpty().mapNotNull { t ->
                        val p = t.point ?: return@mapNotNull null   // 没坐标的是公交线路、品牌词
                        Place(t.name ?: "", listOfNotNull(t.district, t.address).joinToString(" ").ifBlank { null }, LatLon(p.latitude, p.longitude))
                    }))
                }
                requestInputtipsAsyn()
            }
        }.onFailure { if (c.isActive) c.resume(Result.failure(it)) }
    }
}
