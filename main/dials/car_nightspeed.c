// 汽车 · 红色夜间大字车速：红色外圈，顶部时间和档位字母，中间圆点阵车速，底部圆点弧。
// 档位：字母照留，有档位数据时胶囊亮在对应字母上，没有就不画胶囊。续航没有数据时显示「--」。
// 底部点弧是续航表，和续航数字联动：续航有数才亮，亮几成按 fuel_pct；续航「--」时全暗。
#include <math.h>
#include <string.h>
#include <time.h>
#include "uk.h"
#include "app.h"
#include "sys.h"

#define C_BG      0x000000
#define C_RING    0xD72D50
#define C_RING_OUT 0x8A2038
#define C_GLOW2   0x7A0A1C
#define C_GLOW    0x3A0002
#define C_TEXT    0xFDFBFF
#define C_PILL    0xA9A1D6    // 档位胶囊
#define C_DOT     0xF6F5FC
#define C_DOT_OFF 0x7A7A82

// 车速点阵：5×7，点径 11，点距 14，字距 6 点
enum { DOT_D = 11, PITCH = 14, DIGITS = 3, SPD_CX = 232, SPD_CY = 216 };
// 底部点弧：圆心 (231, 228)，半径 155，从 136° 逆时针到 45°
enum { ARC_N = 36, ARC_CX = 231, ARC_CY = 228, ARC_R = 155, ARC_A0 = 136, ARC_A1 = 45,
       ARC_ON = 6, ARC_OFF = 4 };

static const uint8_t glyph[11][7] = {
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},  // 0
    {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},  // 1
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F},  // 2
    {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E},  // 3
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02},  // 4
    {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},  // 5
    {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E},  // 6
    {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},  // 7
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E},  // 8
    {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},  // 9
    {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00},  // -
};

static lv_obj_t *s_dots[DIGITS][7][5];
static lv_obj_t *s_arc[ARC_N];
static lv_obj_t *s_hh, *s_mm, *s_range;
static char s_shown[DIGITS + 1];
static int s_arc_lit = -1;
static lv_obj_t *s_pill;

// 四个档位字母的角度（LVGL 约定）和半径
static const struct { char g; int deg, r; } GEAR[] = {{'P', 217, 167}, {'N', 239, 169}, {'D', 303, 169}, {'R', 325, 165}};

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *font, uint32_t color,
                         int x, int y, const char *text)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(label, text);
    return label;
}

// 缺对应字号时用等比缩放补字高，只允许 90%–110%（230–282）
static void scale_text(lv_obj_t *label, int scale)
{
    lv_obj_set_style_transform_pivot_x(label, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(label, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(label, LV_CLAMP(230, scale, 282), 0);
}

// 圆点，(x, y) 是圆心，d 是直径
static lv_obj_t *dot(lv_obj_t *p, int x, int y, int d, uint32_t c)
{
    return uk_box(p, d, d, LV_RADIUS_CIRCLE, c, 0, LV_ALIGN_TOP_LEFT, x - d / 2, y - d / 2);
}

static void dot_move(lv_obj_t *o, int x, int y, int d)
{
    lv_obj_set_size(o, d, d);
    lv_obj_set_pos(o, x - d / 2, y - d / 2);
}

// 档位字母沿半径 r 的圆摆，(deg 用 LVGL 约定)
static void ring_text(lv_obj_t *p, int r, int deg, const char *t)
{
    float a = deg * 3.14159265f / 180.0f;
    text_at(p, &font_cnb_20, C_TEXT, UK_C + (int)lroundf(r * cosf(a)), UK_C + (int)lroundf(r * sinf(a)), t);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    // 红色外圈：亮芯 5 px（半径 225–229），外侧 2 px、内侧 3 px + 3 px 逐级变暗的辉光
    uk_arc(p, 221, 3, 0, 360, C_GLOW, C_GLOW);
    uk_arc(p, 224, 3, 0, 360, C_GLOW2, C_GLOW2);
    uk_arc(p, 231, 2, 0, 360, C_RING_OUT, C_RING_OUT);
    uk_arc(p, 229, 5, 0, 360, C_RING, C_RING);

    // 时间：时、分用 Roboto Condensed Bold 30（字库没有冒号），冒号用同字体 21 号单独摆
    s_hh = text_at(p, &font_rcb_30, C_TEXT, 217, 66, "--");
    s_mm = text_at(p, &font_rcb_30, C_TEXT, 254, 66, "--");
    lv_obj_t *colon = text_at(p, &font_rcb_21, C_TEXT, 235, 65, ":");
    scale_text(s_hh, 274);
    scale_text(s_mm, 274);
    scale_text(colon, 274);

    // 档位：四个白字母；胶囊垫在当前档位字母下面，没有档位数据不画
    s_pill = uk_arc(p, 179, 24, 208, 18, C_PILL, C_PILL);
    lv_obj_set_style_arc_rounded(s_pill, true, LV_PART_MAIN);
    uk_show(s_pill, false);
    for (int i = 0; i < 4; i++) {
        char t[2] = {GEAR[i].g, 0};
        ring_text(p, GEAR[i].r, GEAR[i].deg, t);
    }

    for (int i = 0; i < DIGITS; i++)
        for (int r = 0; r < 7; r++)
            for (int c = 0; c < 5; c++)
                s_dots[i][r][c] = dot(p, 0, 0, DOT_D, C_DOT);
    text_at(p, &font_cnb_16, C_TEXT, 230, 281, "km/h");

    // 续航：数字右对齐到 x=233，单位左对齐从 x=239 起
    s_range = uk_label(p, &font_rcb_30, C_TEXT, LV_ALIGN_RIGHT_MID, 233 - UK_W, 343 - UK_C);
    lv_obj_set_style_transform_pivot_x(s_range, lv_pct(100), 0);
    lv_obj_set_style_transform_pivot_y(s_range, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(s_range, 236, 0);
    lv_obj_t *km = uk_label(p, &font_rcb_21, C_TEXT, LV_ALIGN_LEFT_MID, 239, 344 - UK_C);
    lv_label_set_text(km, "km");
    lv_obj_set_style_transform_pivot_x(km, 0, 0);
    lv_obj_set_style_transform_pivot_y(km, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(km, 282, 0);

    for (int i = 0; i < ARC_N; i++) {
        float a = (ARC_A0 + (ARC_A1 - ARC_A0) * i / (float)(ARC_N - 1)) * 3.14159265f / 180.0f;
        s_arc[i] = dot(p, ARC_CX + (int)lroundf(ARC_R * cosf(a)), ARC_CY + (int)lroundf(ARC_R * sinf(a)),
                       ARC_OFF, C_DOT_OFF);
    }
    s_shown[0] = 1;   // 强制第一次 update 重排
}

static void show_speed(const char *t)
{
    if (strcmp(t, s_shown) == 0) return;
    snprintf(s_shown, sizeof s_shown, "%.*s", (int)sizeof s_shown - 1, t);
    int n = (int)strlen(t);
    int x0 = SPD_CX - (6 * n - 2) * PITCH / 2;
    int y0 = SPD_CY - 3 * PITCH;
    for (int i = 0; i < DIGITS; i++) {
        int g = i < n ? (t[i] == '-' ? 10 : t[i] - '0') : -1;
        for (int r = 0; r < 7; r++)
            for (int c = 0; c < 5; c++) {
                lv_obj_t *o = s_dots[i][r][c];
                bool on = g >= 0 && (glyph[g][r] >> (4 - c) & 1);
                uk_show(o, on);
                if (on) dot_move(o, x0 + (i * 6 + c) * PITCH, y0 + r * PITCH, DOT_D);
            }
    }
}

static void update(const ride_state_t *s)
{
    // 续航 km，没有数据「--」
    if (s->range_km >= 0) uk_text(s_range, "%d", s->range_km);
    else uk_text(s_range, "--");
    struct tm now;
    if (sys_clock(&now)) {
        uk_text(s_hh, "%02d", now.tm_hour);
        uk_text(s_mm, "%02d", now.tm_min);
    } else {
        uk_text(s_hh, "--");
        uk_text(s_mm, "--");
    }

    char buf[8];
    if (uk_speed_ok(s)) snprintf(buf, sizeof buf, "%d", LV_CLAMP(0, uk_speed(s), 999));
    else snprintf(buf, sizeof buf, "--");
    show_speed(buf);

    // 点弧是续航表：和中间的「续航 km」联动，续航有数才亮。续航 km 没有满量程，
    // 亮几成按油量/电量 fuel_pct 算（续航 ≈ 满箱续航 × 剩余比例）。续航「--」时全暗。
    bool range_ok = s->range_km >= 0 && s->obd_connected && s->has_fuel;
    int lit = range_ok ? (LV_CLAMP(0, s->fuel_pct, 100) * ARC_N + 50) / 100 : 0;
    if (lit != s_arc_lit) {
        s_arc_lit = lit;
        for (int i = 0; i < ARC_N; i++) {
            float a = (ARC_A0 + (ARC_A1 - ARC_A0) * i / (float)(ARC_N - 1)) * 3.14159265f / 180.0f;
            int x = ARC_CX + (int)lroundf(ARC_R * cosf(a)), y = ARC_CY + (int)lroundf(ARC_R * sinf(a));
            bool on = i < lit;
            dot_move(s_arc[i], x, y, on ? ARC_ON : ARC_OFF);
            lv_obj_set_style_bg_color(s_arc[i], lv_color_hex(on ? C_DOT : C_DOT_OFF), 0);
        }
    }

    // 手动挡数字档没有对应字母，按 D（前进）处理
    char g = s->gear;
    int k = -1;
    for (int i = 0; i < 4; i++)
        if (GEAR[i].g == g) k = i;
    if (g >= '1' && g <= '9') k = 2;
    uk_show(s_pill, k >= 0);
    if (k >= 0) lv_arc_set_rotation(s_pill, GEAR[k].deg - 9);
}

const dial_t dial_car_nightspeed = {"nightspeed", create, update, NULL, NULL, DIAL_MAIN};
