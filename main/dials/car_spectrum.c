// 汽车 · 数字时钟加彩色频谱柱：上方大号时钟，中间 32 根红到蓝的频谱柱（带峰值帽和倒影），
// 底部压着三个小表盘缩略（挡在屏幕前面的三块小屏，只画圆屏内能看到的部分：
// 中间那块的续航、车速，左右两块只露出边框、蓝环和橙括号）。
// 没有音频数据，频谱柱按固定高度静止画；没有续航，显示「--」。
#include <time.h>
#include "sys.h"
#include "uk.h"
#include "app.h"
static lv_obj_t *s_range;

#define BG       0x0C0A0F
#define MINI_BG  0x020003
#define MINI_RIM 0x3A383B
#define MINI_DIV 0x2A282B
#define WHITE    0xFFFFFF
#define GREY_TXT 0xB4B0B4
#define BLUE     0x2B6CCC
#define ORANGE   0xE6A848

// 时钟：等宽数字，数字在各自的格里居中；冒号是两个 8 px 方点
// 字体：Orbitron 500（S3GateWide-500），数字高 56，用 font_sw_79（78 号，数字高 56）
#define CLK_FONT  font_sw_79
#define CLK_SCALE 256
enum { CLK_TOP = 103, CLK_BOT = 157 };
static const int CLK_X[4] = {123, 187, 280, 343};

// 频谱柱：宽 12，底边 277；左边、顶边、峰值帽顶边见下表
enum { BAR_N = 32, BAR_W = 12, BAR_BOT = 277, CAP_H = 4, REFL_Y = 281 };
static const uint16_t BAR_X[BAR_N] = {6, 21, 35, 49, 64, 78, 92, 106, 121, 135, 149, 163, 178, 192, 206, 220,
                                      235, 249, 263, 277, 292, 306, 320, 334, 349, 363, 377, 392, 406, 420, 434, 449};
static const uint16_t BAR_TOP[BAR_N] = {233, 236, 233, 249, 262, 254, 218, 205, 200, 194, 202, 204, 207, 220, 212, 217,
                                        248, 262, 233, 225, 217, 230, 262, 259, 264, 269, 272, 273, 246, 217, 228, 264};
static const uint16_t CAP_TOP[BAR_N] = {224, 227, 224, 237, 246, 232, 206, 197, 189, 184, 193, 197, 200, 203, 198, 199,
                                        236, 246, 224, 214, 207, 223, 252, 246, 250, 262, 266, 267, 232, 202, 211, 254};
static const uint32_t BAR_C[BAR_N] = {
    0xEF1D42, 0xF41847, 0xEE1B54, 0xED1A61, 0xF11964, 0xE71D75, 0xEE1A80, 0xEA1C8D,
    0xF016A4, 0xEB1AB0, 0xF013BC, 0xF015CD, 0xEF15D0, 0xF10CE7, 0xF50EF8, 0xF30EF7,
    0xEB12FB, 0xDB17F9, 0xD21CFF, 0xC31FF6, 0xB11EFA, 0xAB20FB, 0x9F22F4, 0x9122FC,
    0x7D25F9, 0x6C30EA, 0x5E2EF0, 0x5530F0, 0x5027EF, 0x4622F8, 0x3826F8, 0x4136F1};

// 小表盘：圆心、边框外半径
enum { MINI_R = 88 };
static const int MINI_X[3] = {52, 236, 420}, MINI_Y[3] = {450, 446, 447};

static lv_obj_t *s_clk[4], *s_speed, *s_dash[2];

static uint32_t scale_rgb(uint32_t c, int num, int den, int add)
{
    int r = (int)((c >> 16) & 0xFF) * num / den + add, g = (int)((c >> 8) & 0xFF) * num / den + add,
        b = (int)(c & 0xFF) * num / den + add;
    return (uint32_t)(LV_MIN(r, 255) << 16 | LV_MIN(g, 255) << 8 | LV_MIN(b, 255));
}

static lv_obj_t *rect(lv_obj_t *p, int x, int y, int w, int h, uint32_t c)
{
    return uk_box(p, w, h, 0, c, 0, LV_ALIGN_TOP_LEFT, x, y);
}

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

// 圆环：外半径 r、边宽 w；filled 时里面填 fill
static void ring(lv_obj_t *p, int cx, int cy, int r, int w, uint32_t c, uint32_t fill, bool filled)
{
    lv_obj_t *o = uk_box(p, 2 * r, 2 * r, LV_RADIUS_CIRCLE, fill, 0, LV_ALIGN_TOP_LEFT, cx - r, cy - r);
    if (!filled) lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(c), 0);
    lv_obj_set_style_border_width(o, w, 0);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, BG, 0, LV_ALIGN_CENTER, 0, 0);

    // 时钟
    for (int i = 0; i < 4; i++) {
        s_clk[i] = text_at(p, &CLK_FONT, WHITE, CLK_X[i], (CLK_TOP + CLK_BOT) / 2, "");
        scale_text(s_clk[i], CLK_SCALE);
    }
    rect(p, 230, 113, 8, 8, WHITE);
    rect(p, 230, 150, 8, 8, WHITE);

    // 频谱柱、峰值帽、倒影（倒影约为柱高的一半，亮度三成多）
    for (int i = 0; i < BAR_N; i++) {
        int h = BAR_BOT + 1 - BAR_TOP[i];
        rect(p, BAR_X[i], BAR_TOP[i], BAR_W, h, BAR_C[i]);
        rect(p, BAR_X[i], CAP_TOP[i], BAR_W, CAP_H, scale_rgb(BAR_C[i], 4, 5, 10));
        rect(p, BAR_X[i], REFL_Y, BAR_W, h * 53 / 100, scale_rgb(BAR_C[i], 35, 100, 6));
    }

    // 三块小屏：黑面灰边
    for (int i = 0; i < 3; i++) ring(p, MINI_X[i], MINI_Y[i], MINI_R, 3, MINI_RIM, MINI_BG, true);
    // 左：蓝环、分隔线
    ring(p, MINI_X[0], MINI_Y[0], 74, 5, BLUE, 0, false);
    rect(p, 0, 416, 104, 1, MINI_DIV);
    // 右：橙括号（只露出左边那条）
    lv_obj_t *a = uk_arc(p, 71, 5, 152, 56, ORANGE, ORANGE);
    lv_obj_align(a, LV_ALIGN_CENTER, MINI_X[2] - UK_C, MINI_Y[2] - UK_C);

    // 中：电池条、续航、白短杠、分隔线、车速
    rect(p, 207, 399, 19, 6, 0x6B6569);
    // 目标字高 6，cnb_10 字高 8：缩到 90% 顶上（需要 8 号字）
    s_range = text_at(p, &font_cnb_10, GREY_TXT, 250, 402, "-- km");
    scale_text(s_range, 231);
    rect(p, 184, 416, 104, 1, MINI_DIV);
    rect(p, 237, 412, 12, 3, 0xC9C5C8);
    s_speed = text_at(p, &font_sw_47, WHITE, 236, 447, "");
    scale_text(s_speed, 276);
    // 47 号字没有「-」，没车速时画两条横杠
    s_dash[0] = rect(p, 236 - 18, 445, 14, 6, WHITE);
    s_dash[1] = rect(p, 236 + 4, 445, 14, 6, WHITE);
}

static void update(const ride_state_t *s)
{
    // 续航 km，没有数据「-- km」
    if (s->range_km >= 0) uk_text(s_range, "%d km", s->range_km);
    else uk_text(s_range, "-- km");
    struct tm t;
    if (sys_clock(&t)) {
        int d[4] = {t.tm_hour / 10, t.tm_hour % 10, t.tm_min / 10, t.tm_min % 10};
        for (int i = 0; i < 4; i++) uk_text(s_clk[i], "%d", d[i]);
    } else {
        for (int i = 0; i < 4; i++) uk_text(s_clk[i], "");   // 没对时：47 号字没有「-」，数字空着
    }
    bool ok = uk_speed_ok(s);
    uk_text(s_speed, ok ? "%d" : "", LV_CLAMP(0, uk_speed(s), 999));
    for (int i = 0; i < 2; i++) uk_show(s_dash[i], !ok);
}

const dial_t dial_car_spectrum = {"spectrum", create, update, NULL, NULL, DIAL_MAIN};
