package io.github.pathgao.s3gate.ui

import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Shapes
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.font.Typeface
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

/*
 * App 的两套配色和尺寸（android/DESIGN.md）。颜色跟 App 图标走：黑底、旋臂蓝 #2563EB、中心浅蓝 #38BDF8。
 * 主操作一律实心旋臂蓝；浅蓝只做「活的」状态（连接环、夜间读数），不当正文字色。跟随系统深浅色。
 * 色值和尺寸只在这里写一份，页面和 ui/components 只从这里取。
 */
@Immutable
data class OrColors(
    val dark: Boolean,
    /** 页面底、卡片底、正文、次要字、分隔线 */
    val bg: Color, val block: Color, val ink: Color, val ink2: Color, val line: Color,
    /** 卡片里的二级底：分段槽、tonal 按钮、进度轨道、图标底块 */
    val surface2: Color,
    /** 描边按钮、输入框的边：比 line 深一档，一眼看出是可以点的框 */
    val outline: Color,
    /** 品牌主色（旋臂蓝）：主按钮底、选中、导航 */
    val brand: Color, val onBrand: Color, val brandSoft: Color,
    /** 品牌蓝当字用（链接、选中标签），保证 4.5:1 */
    val brandText: Color,
    /** 中心浅蓝：已连接的环、夜间读数的发光色 */
    val sky: Color,
    /** 旧名字，保留给现有页面：路线、导航 = 品牌蓝 */
    val road: Color, val roadText: Color,
    /** 旧名字：主操作 = 品牌蓝 */
    val strong: Color, val onStrong: Color,
    /** 反色块（记录中的时长格）：白天近黑、夜间近白 */
    val inverse: Color, val onInverse: Color,
    val blue: Color, val ok: Color, val err: Color, val warn: Color, val onWarn: Color,
    /** 错误红实底上的字 */
    val onErr: Color,
    /** 警告色当字用 */
    val warnText: Color,
    /** 区间色、黄色这些亮底上的字：一律近黑 */
    val onBright: Color,
    /** 徽章和提示条的浅底（状态色的低饱和版本），上面放对应的状态色字 */
    val okSoft: Color, val errSoft: Color, val warnSoft: Color, val roadSoft: Color, val blueSoft: Color,
    /** 页眉和页面同底 */
    val header: Color, val onHeader: Color, val onHeader2: Color,
    /** 控件圆角（按钮、输入、横条）；卡片用 radius + 4 */
    val radius: Dp,
    /** 数据格：格间距和格子圆角 */
    val tileGap: Dp, val tileRadius: Dp,
    val map: MapColors,
)

@Immutable
data class MapColors(val land: Color, val block: Color, val park: Color, val water: Color, val road: Color, val edge: Color, val label: Color, val routeCase: Color)

private val NearBlack = Color(0xFF0B1220)
/** 图标旋臂蓝 */
val Brand = Color(0xFF2563EB)
/** 图标中心浅蓝 */
val Sky = Color(0xFF38BDF8)

val Day = OrColors(
    dark = false,
    bg = Color(0xFFF5F7FA), block = Color.White, ink = NearBlack, ink2 = Color(0xFF5A6577), line = Color(0xFFE2E7EF),
    surface2 = Color(0xFFEDF1F6), outline = Color(0xFFB9C3D3),
    brand = Brand, onBrand = Color.White, brandSoft = Color(0xFFE3EBFD), brandText = Color(0xFF1D4ED8), sky = Sky,
    road = Brand, roadText = Color(0xFF1D4ED8), strong = Brand, onStrong = Color.White,
    inverse = NearBlack, onInverse = Color.White,
    blue = Brand, ok = Color(0xFF15803D), err = Color(0xFFDC2626), warn = Color(0xFFFBBF24), onWarn = Color(0xFF1C1300), onErr = Color.White,
    warnText = Color(0xFF92400E), onBright = NearBlack,
    okSoft = Color(0xFFDCFCE7), errSoft = Color(0xFFFEE2E2), warnSoft = Color(0xFFFEF3C7), roadSoft = Color(0xFFE3EBFD), blueSoft = Color(0xFFE3EBFD),
    header = Color(0xFFF5F7FA), onHeader = NearBlack, onHeader2 = Color(0xFF5A6577),
    radius = 12.dp, tileGap = 8.dp, tileRadius = 12.dp,
    map = MapColors(Color(0xFFF6F4EF), Color(0xFFECE9E2), Color(0xFFD9EDCF), Color(0xFFBFDDF5), Color.White, Color(0xFFD8D3CA), Color(0xFF6B6F75), Color(0x597A4100)),
)

val Night = OrColors(
    dark = true,
    bg = Color(0xFF05070B), block = Color(0xFF11161F), ink = Color(0xFFF1F5F9), ink2 = Color(0xFF8C98A9), line = Color(0xFF1E2633),
    surface2 = Color(0xFF1A2230), outline = Color(0xFF3A4658),
    brand = Brand, onBrand = Color.White, brandSoft = Color(0xFF12224A), brandText = Color(0xFF7AB0FF), sky = Sky,
    road = Brand, roadText = Color(0xFF7AB0FF), strong = Brand, onStrong = Color.White,
    inverse = Color(0xFFF1F5F9), onInverse = Color(0xFF05070B),
    blue = Color(0xFF7AB0FF), ok = Color(0xFF4ADE80), err = Color(0xFFF87171), warn = Color(0xFFFBBF24), onWarn = Color(0xFF1C1300), onErr = Color(0xFF1A0006),
    warnText = Color(0xFFFBBF24), onBright = Color(0xFF000000),
    okSoft = Color(0xFF0F2A1A), errSoft = Color(0xFF3A1418), warnSoft = Color(0xFF33280A), roadSoft = Color(0xFF12224A), blueSoft = Color(0xFF12224A),
    header = Color(0xFF05070B), onHeader = Color(0xFFF1F5F9), onHeader2 = Color(0xFF8C98A9),
    radius = 12.dp, tileGap = 8.dp, tileRadius = 12.dp,
    map = MapColors(Color(0xFF12171B), Color(0xFF182027), Color(0xFF16281F), Color(0xFF132C44), Color(0xFF34404C), Color(0xFF0E1114), Color(0xFF8D97A1), Color(0x99000000)),
)

/**
 * 区间色 Z1–Z7，和码表 visual.md 2.2 一一对应（心率用前五个）。App 是自发光屏，取比码表略深、略饱和的一档，色相不变：
 *
 * | 级 | 码表 | App | 色相 |
 * |---|---|---|---|
 * | Z1 灰 | #D5D9DE | #C2C7CE | — |
 * | Z2 蓝 | #74A8FF | #5C97FF | 218° |
 * | Z3 绿 | #80D693 | #5CCB76 | 133° |
 * | Z4 黄 | #FFE24D | #FFD91A | 50° |
 * | Z5 红 | #FF6F8A | #FF5A78 | 349° |
 * | Z6 洋红 | #EB8AE6 | #E26ADC | 303° |
 * | Z7 紫 | #D2C2FF | #B9A0FF | 256° |
 *
 * 色片上的字一律近黑（对比度 6.1 以上）。两套主题共用。
 */
val ZONES = listOf(0xFFC2C7CE, 0xFF5C97FF, 0xFF5CCB76, 0xFFFFD91A, 0xFFFF5A78, 0xFFE26ADC, 0xFFB9A0FF).map(::Color)

/** 码表屏的预览（数据页缩略、插件预览、码表外形图）：按码表白天屏画，不随 App 深浅色变 */
object DeviceScreen {
    val bg = Color.White
    val ink = NearBlack
    val ink2 = Color(0xFF545A62)
    val line = NearBlack
    val alert = Color(0xFFFFD400)
    val body = Color(0xFF26292D)
    val bodyTop = Color(0xFF3A3E44)
    val edgeOff = Color(0xFF55595F)
    /** 数据页预览：格间 1 单位细线和码表白天 C_LINE 一样（firmware/ui/ui.c） */
    val hairline = Color(0xFFC9C4BB)
    /** 插件格右上角的蓝三角（C_LINK） */
    val link = Color(0xFF1F5FD6)
    /** 区间号签 Z1–Z7，取固件 ui_zone_rgb 现在的值，预览和模拟器截图一致 */
    val zones = listOf(0xFF9AA0A6, 0xFF2F7DF0, 0xFF1FA34A, 0xFFF2C200, 0xFFE5262B, 0xFFE0359F, 0xFF9B6BFF).map(::Color)
}

/** 和主题无关的尺寸。触控区不小于 48，列表行不小于 56（app.md 第 6 节） */
object Dims {
    val touch = 48.dp
    val row = 56.dp
    val page = 16.dp
    val button = 52.dp
    val buttonLarge = 56.dp
    val iconBox = 40.dp
    val icon = 22.dp
    val buttonSmall = 40.dp
    val bigAction = 72.dp
    /** 行车中要点的按钮（导航卡片、全屏地图页）：不小于 64（oil-ui 评审 V1、V10） */
    val drive = 64.dp
    val sectionGap = 20.dp
    /** 卡片内边距 */
    val card = 16.dp
}

val LocalOr = staticCompositionLocalOf { Day }

/** 当前配色。`or.road` 这样取 */
val or: OrColors @Composable get() = LocalOr.current

private fun scheme(c: OrColors) = if (c.dark) darkColorScheme(
    primary = c.brand, onPrimary = c.onBrand, primaryContainer = c.brandSoft, onPrimaryContainer = c.brandText,
    secondary = c.sky, onSecondary = Color.Black, secondaryContainer = c.surface2, onSecondaryContainer = c.ink,
    background = c.bg, onBackground = c.ink, surface = c.block, onSurface = c.ink,
    surfaceVariant = c.surface2, onSurfaceVariant = c.ink2, surfaceContainerHighest = c.surface2,
    surfaceContainer = c.block, surfaceContainerHigh = c.block, surfaceContainerLow = c.block,
    outline = c.outline, outlineVariant = c.line, error = c.err, onError = c.onErr,
) else lightColorScheme(
    primary = c.brand, onPrimary = c.onBrand, primaryContainer = c.brandSoft, onPrimaryContainer = c.brandText,
    secondary = c.brandText, onSecondary = Color.White, secondaryContainer = c.surface2, onSecondaryContainer = c.ink,
    background = c.bg, onBackground = c.ink, surface = c.block, onSurface = c.ink,
    surfaceVariant = c.surface2, onSurfaceVariant = c.ink2, surfaceContainerHighest = c.surface2,
    surfaceContainer = c.block, surfaceContainerHigh = c.block, surfaceContainerLow = c.block,
    outline = c.outline, outlineVariant = c.line, error = c.err, onError = c.onErr,
)

private val type = Typography().let { t ->
    t.copy(
        headlineSmall = t.headlineSmall.copy(fontSize = 22.sp, fontWeight = FontWeight.Bold),
        titleLarge = t.titleLarge.copy(fontSize = 20.sp, fontWeight = FontWeight.Bold),
        titleMedium = t.titleMedium.copy(fontSize = 16.sp, fontWeight = FontWeight.Bold),
        bodyLarge = t.bodyLarge.copy(fontSize = 16.sp),
        labelMedium = t.labelMedium.copy(fontSize = 13.sp),
    )
}

/** 数字用窄体粗字，和码表的 Roboto Condensed Bold 一致（ui.md 14.2）；安卓自带的 sans-serif-condensed 就是它 */
val NumericFont = FontFamily(Typeface(android.graphics.Typeface.create("sans-serif-condensed", android.graphics.Typeface.BOLD)))

/** 大数字：窄体、粗、等宽数字 */
val Numeric = TextStyle(fontFamily = NumericFont, fontWeight = FontWeight.Bold, fontFeatureSettings = "tnum")

@Composable
fun GateTheme(dark: Boolean = isSystemInDarkTheme(), content: @Composable () -> Unit) {
    val c = if (dark) Night else Day
    CompositionLocalProvider(LocalOr provides c) {
        MaterialTheme(colorScheme = scheme(c), typography = type,
            shapes = Shapes(small = RoundedCornerShape(c.radius), medium = RoundedCornerShape(c.radius), large = RoundedCornerShape(c.radius + 4.dp), extraLarge = RoundedCornerShape(24.dp)),
            content = content)
    }
}

/** 和路有关的主操作（开始导航）：品牌蓝底白字 */
@Composable
fun roadButtonColors() = ButtonDefaults.buttonColors(containerColor = or.brand, contentColor = or.onBrand)

/** 其他主操作：同样是品牌蓝底白字 */
@Composable
fun strongButtonColors() = ButtonDefaults.buttonColors(containerColor = or.brand, contentColor = or.onBrand)
