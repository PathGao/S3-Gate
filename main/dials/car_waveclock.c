// 汽车 · 数字时钟加横向彩色波形：青色发光外环，上方大号时钟，中间红到紫到蓝的波形，
// 底部续航小字和一段绿色短弧。没有续航，显示「-- km」。绿弧按油量/电量 fuel_pct 从左往右填，没读到只剩暗槽。
// 波形跟着音乐跳（main/music_spec.h：手机频谱优先，没有就用仪表麦克风）：每列以 WAVE_MID 为中线上下对称，
// 高度来自频谱（左低音右高音），颜色、位置、宽度不变。没有频谱时是一条平线；演示固件没收到过频谱时按固定形状静止画。
#include <math.h>
#include <time.h>
#include "sys.h"
#include "uk.h"
#include "app.h"
#include "music_spec.h"
static lv_obj_t *s_range, *s_fuel;

#define BG_TOP   0x041C3E
#define BG_BOT   0x0A0322
#define HAZE     0x1E0434
#define CYAN     0x18FFFA
#define CYAN_IN  0xA8F8FA
#define CLK_C    0xF6EEFF
#define TXT_C    0xE6DEF2
#define GREEN    0x18FF96
#define GREEN_OFF 0x0B3A32   // 油量弧空槽

// 时钟：DejaVu Sans 加粗约 80 px（「1」带底座），数字高 59；
// 用 font_djb_80（DejaVu Sans 加粗 77 单位，74 号：数字高 60、「0」宽 41、笔画 10–11）。
// 冒号不用字体自带的：它的点 11 px、上下点在 141–181，要的是 7 px 点、在 147–167，所以自己画两个圆点
#define CLK_FONT  font_djb_80
#define CLK_SCALE 256
enum { CLK_Y = 154 };
static const int CLK_X[4] = {150, 201, 267, 317};

// 波形：每 5 px 一列，顶边、底边、上段颜色、下段颜色
enum { WAVE_N = 68, WAVE_X0 = 69, WAVE_STEP = 5, WAVE_DY = 4 };   // 表里的 y 是早先裁框量的，整体上移 4
static const uint16_t WAVE_T[WAVE_N] = {
    261, 257, 257, 260, 261, 262, 262, 259, 258, 257, 257, 257, 256, 254, 252, 246, 243, 240, 233, 232, 230, 229, 228,
    228, 229, 233, 236, 241, 241, 239, 238, 236, 234, 235, 241, 243, 247, 251, 254, 257, 256, 250, 242, 239, 238, 238,
    238, 243, 247, 252, 261, 252, 252, 255, 263, 255, 250, 250, 251, 245, 240, 234, 225, 222, 225, 233, 235, 264};
static const uint16_t WAVE_B[WAVE_N] = {
    294, 302, 304, 304, 304, 303, 303, 303, 303, 304, 304, 304, 304, 304, 304, 306, 308, 309, 312, 313, 313, 314, 313,
    313, 312, 309, 308, 307, 306, 307, 307, 308, 308, 307, 303, 302, 299, 296, 294, 292, 294, 296, 298, 302, 302, 302,
    301, 298, 296, 291, 289, 293, 295, 293, 291, 292, 293, 294, 293, 295, 299, 301, 302, 305, 302, 296, 289, 279};
static const uint32_t WAVE_C1[WAVE_N] = {
    0x960053, 0xE60072, 0xE0006D, 0xD80056, 0xD3005A, 0xE30073, 0xEC0089, 0xEB008C, 0xF90090, 0xF5008B, 0xE70088,
    0xE2008D, 0xE4009F, 0xD0008B, 0xDA00A3, 0xD2009C, 0xE100CC, 0xE900E6, 0xDD00D7, 0xE500F5, 0xE600F2, 0xE900F5,
    0xE200F0, 0xEF00F4, 0xE400F3, 0xEA00F7, 0xDF00F2, 0xDF00E2, 0xDB00E7, 0xE300EA, 0xEC00F2, 0xEA00E6, 0xED00EB,
    0xE700E9, 0xE900EC, 0xE400E5, 0xDD00E8, 0xE100E8, 0xB100CA, 0x8D00B9, 0xA100C9, 0x9B00CA, 0x9400C8, 0xC600E6,
    0xD900F2, 0xDD00F7, 0xC200E9, 0x8500BD, 0x47009E, 0x260068, 0x360087, 0x180076, 0x14008E, 0x230099, 0x2A00B4,
    0x100099, 0x1500B6, 0x1400CC, 0x0C00C9, 0x0600C3, 0x0500D8, 0x0300E3, 0x0400E7, 0x0500EA, 0x0300DF, 0x02028A,
    0x010865, 0x000672};
static const uint32_t WAVE_C2[WAVE_N] = {
    0x900046, 0xCE0045, 0xE20037, 0xE2003B, 0xE5003E, 0xE90042, 0xE80040, 0xE70041, 0xE90045, 0xED004C, 0xEF004F,
    0xF0004E, 0xEE0055, 0xEC0057, 0xE8005E, 0xE2006D, 0xE2007F, 0xDF008A, 0xE20080, 0xE6008B, 0xE60096, 0xE900A2,
    0xE400A5, 0xE700B6, 0xE700B6, 0xE600C0, 0xE700C7, 0xE200C6, 0xE300CF, 0xE000C8, 0xE500CD, 0xE300C9, 0xEB00DB,
    0xE600DD, 0xE400DC, 0xE600DD, 0xD600CF, 0xE400DC, 0xCC00CE, 0xB700C2, 0xB100C1, 0xB600D9, 0xB400DE, 0xA300EC,
    0xA100F0, 0x9B00EE, 0x9400E7, 0x8D00DE, 0x7500CC, 0x4200B2, 0x2B00A9, 0x2C00B8, 0x2100C2, 0x1500BA, 0x0600B2,
    0x0800BF, 0x0600D5, 0x0100D7, 0x0000CF, 0x0000DF, 0x0000D7, 0x0200DE, 0x0400DC, 0x0500E0, 0x0200D8, 0x0400D5,
    0x0300B9, 0x020477};

static lv_obj_t *s_clk[4];

// 跟音乐跳：中线 y（各列中点的平均）、平线时的半高、满格时多出的半高
enum { WAVE_MID = 269, BAR_H0 = 2, BAR_AMP = 44 };
static lv_obj_t *s_col[WAVE_N];
static int16_t s_top[WAVE_N], s_hgt[WAVE_N];   // 现在画着的，没变不动
static ms_view_t s_view;

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, t);
    return l;
}

// 等比缩放只许 90%–110%
static void scale_text(lv_obj_t *l, int scale)
{
    lv_obj_set_style_transform_pivot_x(l, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(l, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(l, LV_CLAMP(231, scale, 281), 0);
}

// 整圈圆环：外半径 r、宽 w
static lv_obj_t *ring(lv_obj_t *p, int r, int w, uint32_t c)
{
    lv_obj_t *o = uk_box(p, 2 * r, 2 * r, LV_RADIUS_CIRCLE, 0, 0, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(c), 0);
    lv_obj_set_style_border_width(o, w, 0);
    return o;
}

static void create(lv_obj_t *p)
{
    // 底：上深蓝、下深紫的竖向渐变
    lv_obj_t *bg = uk_box(p, UK_W, UK_W, 0, BG_TOP, 0, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_grad_color(bg, lv_color_hex(BG_BOT), 0);
    lv_obj_set_style_bg_grad_dir(bg, LV_GRAD_DIR_VER, 0);

    // 波形周围的紫色光晕：圆角块加同色软阴影
    lv_obj_t *haze = uk_box(p, 280, 40, 20, HAZE, 0, LV_ALIGN_TOP_LEFT, 95, 247);
    lv_obj_set_style_shadow_color(haze, lv_color_hex(HAZE), 0);
    lv_obj_set_style_shadow_width(haze, 110, 0);
    lv_obj_set_style_shadow_spread(haze, 10, 0);

    // 外环往里的青色辉光：一圈圈由亮到暗
    static const uint32_t glow[] = {0x11666F, 0x064F63, 0x053C5C};
    for (int i = 0; i < 3; i++) ring(p, 209 - 3 * i, 3, glow[i]);
    // 外环：外圈青、里圈泛白
    ring(p, 233, 16, CYAN);
    ring(p, 217, 8, CYAN_IN);

    // 时钟：四位数字各自摆在固定位置，冒号是两个小圆点
    for (int i = 0; i < 4; i++) {
        s_clk[i] = text_at(p, &CLK_FONT, CLK_C, CLK_X[i], CLK_Y, "");
        scale_text(s_clk[i], CLK_SCALE);
    }
    uk_box(p, 7, 7, 3, CLK_C, 0, LV_ALIGN_TOP_LEFT, 230, 147);
    uk_box(p, 7, 7, 3, CLK_C, 0, LV_ALIGN_TOP_LEFT, 230, 161);

    // 波形：每列上段到下段竖向渐变
    for (int i = 0; i < WAVE_N; i++) {
        lv_obj_t *c = uk_box(p, WAVE_STEP, WAVE_B[i] + 1 - WAVE_T[i], 0, WAVE_C1[i], 0, LV_ALIGN_TOP_LEFT,
                             WAVE_X0 + WAVE_STEP * i, WAVE_T[i] - WAVE_DY);
        lv_obj_set_style_bg_grad_color(c, lv_color_hex(WAVE_C2[i]), 0);
        lv_obj_set_style_bg_grad_dir(c, LV_GRAD_DIR_VER, 0);
        s_col[i] = c;
        s_top[i] = -1;
    }
    ms_view_reset(&s_view);
    music_spec_want(true);

    // 续航小字、绿色短弧（圆心 237,231，66°–113°）
    s_range = text_at(p, &font_cnb_20, TXT_C, 241, 371, "-- km");
    s_fuel = uk_arc(p, 173, 11, 66, 47, GREEN_OFF, GREEN);
    lv_arc_set_mode(s_fuel, LV_ARC_MODE_REVERSE);   // 从左端（113°）往右填
    lv_obj_align(s_fuel, LV_ALIGN_CENTER, 4, -2);
}

// 波形高度跟频谱：段之间三次插值到 68 列
static void bars(const ride_state_t *s)
{
    if (music_spec_demo() && ms_view_never(s)) return;   // 演示固件：保留固定形状
    if (ms_view_step(&s_view, s, uk_now_ms)) uk_anim_for(200);   // 还在动（有数据或正在落回平线）就接着刷
    for (int i = 0; i < WAVE_N; i++) {
        int half = BAR_H0 + (int)lroundf(ms_view_at(&s_view, (float)i / (WAVE_N - 1)) * BAR_AMP);
        int top = WAVE_MID - half, h = 2 * half;
        if (top == s_top[i] && h == s_hgt[i]) continue;
        s_top[i] = (int16_t)top;
        s_hgt[i] = (int16_t)h;
        lv_obj_set_y(s_col[i], top);
        lv_obj_set_height(s_col[i], h);
    }
}

static void update(const ride_state_t *s)
{
    bars(s);
    // 续航 km，没有数据「-- km」
    if (s->range_km >= 0) uk_text(s_range, "%d km", s->range_km);
    else uk_text(s_range, "-- km");
    uk_arc_set(s_fuel, s->obd_connected && s->has_fuel ? LV_CLAMP(0, s->fuel_pct, 100) * 10 : 0);
    struct tm t;
    if (sys_clock(&t)) {
        int d[4] = {t.tm_hour / 10, t.tm_hour % 10, t.tm_min / 10, t.tm_min % 10};
        for (int i = 0; i < 4; i++) uk_text(s_clk[i], "%d", d[i]);
    } else {
        for (int i = 0; i < 4; i++) uk_text(s_clk[i], "-");
    }
}

static void destroy(void) { music_spec_want(false); }

const dial_t dial_car_waveclock = {"waveclock", create, update, destroy, NULL, DIAL_MAIN};
