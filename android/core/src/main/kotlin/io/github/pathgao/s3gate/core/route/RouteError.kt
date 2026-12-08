package io.github.pathgao.s3gate.core.route

import io.github.pathgao.s3gate.core.gate.proto.Mode

/** 地图 SDK 算路失败：错误码和原始说明原样带着，界面只在「详情」里给人看 */
class CalcFailure(val code: Int?, val detail: String?) :
    Exception("算路失败（错误码 ${code ?: "空"}${detail?.let { "，$it" } ?: ""}）")

/** 地图 SDK 当场拒绝算路（多半是没定位或 Key 不对） */
class CalcRefused(why: String) : Exception(why)

/** 地点搜索失败 */
class SearchFailure(val code: Int) : Exception("搜索失败（错误码 $code）")

/**
 * 失败给人看的样子（oil-ui 评审 V4、V5）：一句人话 [title]、一个能用的按钮 [fix]，错误码和原始异常收进 [detail]。
 * 纯逻辑，App 的选路页、导航卡片、搜索框共用。
 */
object RouteError {
    /** 失败后能点的那一个按钮 */
    enum class Fix(val label: String) {
        RETRY("重试"),
        /** 摩托算不出来：换成汽车、打开不走高速再算 */
        USE_CAR("改用汽车、不走高速再算"),
    }

    data class Explained(val title: String, val fix: Fix, val detail: String?)

    /** 网络类错误码：导航 SDK 的 2（网络超时或失败），搜索 SDK 的 18xx（连不上、超时、域名解析不了） */
    fun isNetwork(code: Int?) = code == 2 || code != null && code in 1800..1899

    /** 算路失败 → 人话。[mode] 是这次算路的车型 */
    fun calc(e: Throwable?, mode: Mode): Explained {
        val detail = e?.message
        if (e is CalcRefused) return Explained("还没定位到，等手机定位好再算", Fix.RETRY, detail)
        if (e !is CalcFailure) return Explained(if (detail?.contains("超时") == true) "算路没回音，网络可能不好" else "没算出路线", Fix.RETRY, detail)
        val c = e.code
        // 16 = 没有这个服务的权限；摩托车算路要单独开通，没开通时还会带 rest 错误码 10012
        val noPermission = c == 16 || e.detail?.contains("10012") == true
        return when {
            isNetwork(c) -> Explained("没网，连上网后再算", Fix.RETRY, detail)
            noPermission && mode == Mode.MOTO -> Explained("这条路摩托算不出来", Fix.USE_CAR, detail)
            c == 20 -> Explained("起点到终点太远，算不了", Fix.RETRY, detail)
            c in setOf(3, 6, 10, 11, 12, 21) -> Explained("这几个点之间找不到能走的路，换个终点或途经点试试", Fix.RETRY, detail)
            else -> Explained("没算出路线", Fix.RETRY, detail)
        }
    }

    /** 搜索失败 → 人话。没网时「没网，连上后再搜」 */
    fun search(e: Throwable?): Explained {
        val code = (e as? SearchFailure)?.code
        return if (isNetwork(code)) Explained("没网，连上后再搜", Fix.RETRY, e?.message)
        else Explained("搜索没成功", Fix.RETRY, e?.message)
    }

    /** 搜到 0 条时结果区那句话（V8） */
    fun noResult(keyword: String) = "没搜到「${keyword.trim()}」，换个说法试试"
}
