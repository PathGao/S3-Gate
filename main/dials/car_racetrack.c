// 汽车 · 赛道斜刻度：左侧弯曲的赛道刻度带（0–180，数字沿切线斜排，绿色从 0 填到车速），
// 白色虚线内环，顶部时间，中间大号车速，胎压没有数据显示「--」，档位没有数据时也是「--」，温度是车内温度（估算），底部四格油量。
// 中间的文字按左右对称的胎压读数定中轴，中轴比虚线圈圆心偏左约 8 px。
// 底图里的皮革纹理和刻度带的网纹没有做（需要底图），用纹理的平均色顶上。
#include <math.h>
#include "uk.h"
#include "app.h"
#include "sys.h"
static lv_obj_t *s_gear;

#define C_BG      0x060A09
#define C_DASH    0xE4E4E6
#define C_LINE_IN 0x3A3E3E
#define C_LINE_OUT 0x828486
#define C_BAND    0x2F3233
#define C_FILL    0x3A7034
#define C_LABEL   0xCDCFD1
#define C_TAB     0x363A3A
#define C_TAB_EDGE 0x747878
#define C_TEXT    0xD8D8DE
#define C_TIME    0xD2D2D4
#define C_SMALL   0xC8C9CB
#define C_RED     0xA61E1C
#define C_CAPS_OFF 0x3A3C3E
#define C_FUEL_ON 0x7BA562
#define C_FUEL_OFF 0x3A3C3E

enum {
    DASH_R = 177, DASH_W = 5, DASH_N = 28,          // 虚线圈：中线半径 174.5，28 段，每段 7°
    // 刻度带的圆心比屏心偏左上（-5, -9）：0 那头贴着虚线圈，180 那头离得远
    BAND_DX = -5, BAND_DY = -9,
    LINE_IN_R = 184, BAND_R = 212, BAND_W = 27, LINE_OUT_R = 218,
    BAND_A0 = 107, BAND_A1 = 246,                   // 刻度带两端
    LABEL_R = 189,
    MAX_KMH = 180,
    AXIS = UK_C - 2,   // 中间文字的中轴
};
#define SCALE_A0   112.5f     // 0 km/h 的角度（绕刻度带圆心）
#define SCALE_STEP 0.71f      // 每 km/h 多少度（180 在 240.3°）

static lv_obj_t *s_fill, *s_speed, *s_time, *s_fuel[4], *s_cabin;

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

static lv_obj_t *band(lv_obj_t *p, int r, int w, int start, int sweep, uint32_t c, bool round)
{
    lv_obj_t *a = uk_arc(p, r, w, start, sweep, c, c);
    lv_obj_set_style_arc_rounded(a, round, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, round, LV_PART_INDICATOR);
    return a;
}

// 绕刻度带圆心的弧
static lv_obj_t *track(lv_obj_t *p, int r, int w, int start, int sweep, uint32_t c)
{
    lv_obj_t *a = band(p, r, w, start, sweep, c, false);
    lv_obj_align(a, LV_ALIGN_CENTER, BAND_DX, BAND_DY);
    return a;
}

static float kmh_deg(int v)
{
    return SCALE_A0 + SCALE_STEP * LV_CLAMP(0, v, MAX_KMH);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);

    // 顶部时间所在的凸台：左端一块浅色斜边，台面网纹
    band(p, 232, 32, 248, 38, C_TAB, false);
    band(p, 232, 9, 248, 15, C_TAB_EDGE, false);

    // 刻度带：外细线、带身、绿色填充、内细线
    track(p, LINE_OUT_R, 2, BAND_A0 - 3, BAND_A1 - BAND_A0 + 3, C_LINE_OUT);
    track(p, BAND_R, BAND_W, BAND_A0, BAND_A1 - BAND_A0, C_BAND);
    s_fill = track(p, BAND_R, BAND_W, BAND_A0, 1, C_FILL);
    uk_show(s_fill, false);
    track(p, LINE_IN_R, 2, BAND_A0, BAND_A1 - BAND_A0, C_LINE_IN);
    band(p, LINE_IN_R - 1, 2, 290, 170, C_LINE_IN, false);   // 右半圈虚线外侧的细线

    // 刻度数字：沿切线斜排，字头朝圆心
    for (int v = 0; v <= MAX_KMH; v += 20) {
        float a = kmh_deg(v), t = a * 3.14159265f / 180.0f;
        char s[12];
        snprintf(s, sizeof s, "%d", v);
        lv_obj_t *l = text_at(p, &font_rcb_21, C_LABEL, UK_C + BAND_DX + (int)lroundf(LABEL_R * cosf(t)),
                              UK_C + BAND_DY + (int)lroundf(LABEL_R * sinf(t)), s);
        lv_obj_set_style_transform_pivot_x(l, lv_pct(50), 0);
        lv_obj_set_style_transform_pivot_y(l, lv_pct(50), 0);
        lv_obj_set_style_transform_rotation(l, (int)lroundf((a + 90) * 10), 0);
    }

    // 白色虚线内环
    for (int i = 0; i < DASH_N; i++)
        band(p, DASH_R, DASH_W, (int)lroundf(i * 360.0f / DASH_N), 7, C_DASH, true);

    // 右侧小胶囊（指示灯，没有数据，画成灰色不亮）
    lv_obj_t *caps = uk_box(p, 13, 45, 6, C_CAPS_OFF, 0, LV_ALIGN_CENTER, 446 - UK_C, 183 - UK_C);
    lv_obj_set_style_transform_pivot_x(caps, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(caps, lv_pct(50), 0);
    lv_obj_set_style_transform_rotation(caps, -140, 0);

    // 时间
    s_time = text_at(p, &font_lato_35, C_TIME, 224, 24, "--:--");   // 居凸台中间（凸台中线在 267°）

    // 车内温度，右端对齐在 x = 186
    lv_obj_t *temp = s_cabin = uk_label(p, &font_lato_30, C_SMALL, LV_ALIGN_TOP_LEFT, 86, 0);
    lv_obj_set_width(temp, 100);
    lv_obj_set_style_text_align(temp, LV_TEXT_ALIGN_RIGHT, 0);
    lv_label_set_text(temp, "--°C");
    lv_obj_update_layout(temp);
    lv_obj_set_y(temp, 109 - lv_obj_get_height(temp) / 2);

    // 档位
    s_gear = text_at(p, &font_mb_82, C_TEXT, AXIS, 91, "--");
    scale_text(s_gear, 241);

    // 车速
    s_speed = text_at(p, &font_sw_110, C_TEXT, AXIS, 212, "--");
    scale_text(s_speed, 262);

    // 胎压（没有数据）和中间的红色车形
    static const int TX[2] = {AXIS - 45, AXIS + 45}, TY[2] = {312, 344};
    for (int i = 0; i < 4; i++)
        text_at(p, &font_lato_26, C_SMALL, TX[i & 1], TY[i >> 1], "--");
    lv_obj_t *car = uk_box(p, 31, 56, 14, 0, C_RED, LV_ALIGN_TOP_LEFT, AXIS - 15, 295);
    lv_obj_set_style_bg_opa(car, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(car, 4, 0);

    // 底部四格油量
    // 沿 r≈207 的圆弧摆，从左往右点亮
    for (int i = 0; i < 4; i++)
        s_fuel[i] = band(p, 218, 22, 98 - i * 7, 6, C_FUEL_OFF, false);
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    // 车内温度：板上 IMU 片上温度减偏移的估算值（设置键 ctof），没有时「--」
    if (s->has_cabin) uk_text(s_cabin, "%d°C", s->cabin_c);
    else uk_text(s_cabin, "--°C");
    bool ok = uk_speed_ok(s);
    int v = ok ? uk_speed(s) : 0;
    uk_text(s_speed, ok ? "%d" : "--", v);

    // 绿色从带头填到车速处
    int end = ok ? (int)lroundf(kmh_deg(v)) : BAND_A0;
    uk_show(s_fill, end > BAND_A0);
    if (end > BAND_A0) lv_arc_set_bg_angles(s_fill, 0, end - BAND_A0);

    struct tm t;
    if (sys_clock(&t)) uk_text(s_time, "%02d:%02d", t.tm_hour, t.tm_min);
    else uk_text(s_time, "--:--");

    int lit = s->obd_connected && s->has_fuel ? (LV_CLAMP(0, s->fuel_pct, 100) + 12) / 25 : 0;
    for (int i = 0; i < 4; i++) {
        uint32_t c = i < lit ? C_FUEL_ON : C_FUEL_OFF;
        lv_obj_set_style_arc_color(s_fuel[i], lv_color_hex(c), LV_PART_MAIN);
    }
}

const dial_t dial_car_racetrack = {"racetrack", create, update, NULL, NULL, DIAL_MAIN};
