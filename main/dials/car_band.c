// 汽车 · 宽刻度带车速续航
// 灰色宽刻度带 0–180 km/h，150 以上橙区，短指针指当前车速。
// 底部绿弧用油量/电量（fuel_pct）；续航没有数据时显示「-- 公里」。
#include "uk.h"
#include "app.h"
#include <math.h>

#define C_BG     0x0A0F10
#define C_BAND   0x3A3139
#define C_ORANGE 0xA43E19
#define C_LABEL  0xF0E4EC
#define C_NEEDLE 0xF4E6EE
#define C_WHITE  0xF2F0F4
#define C_CAP    0xC8C4CA
#define C_GREEN  0x2A8A26
#define C_TRACK  0x4D4D4F

enum {
    BAND_R = 216, BAND_W = 64, BAND_START = 157, BAND_END = 362,
    MAX_KMH = 180,
    NEEDLE_IN = 144, NEEDLE_OUT = 206,
};
// 每 20 km/h 一个刻度数字的角度，逐个定：160、180 比均分处再往后约 1–1.5°
static const float la[] = {165.3f, 185.0f, 204.8f, 224.4f, 243.5f, 262.9f, 282.5f, 302.1f, 322.4f, 342.6f};

static lv_obj_t *s_speed, *s_needle, *s_range, *s_fuel;
static DIAL_BSS lv_point_precise_t s_pts[2];

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *font, uint32_t color,
                         int x, int y, const char *text)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(label, text);
    return label;
}

// 缺对应字号时用等比缩放补字高，只许 90%–110%（231–281）。
static void scale_text(lv_obj_t *label, int scale)
{
    lv_obj_set_style_transform_pivot_x(label, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(label, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(label, LV_CLAMP(231, scale, 281), 0);
}

// 车速 → 角度：在刻度数字之间线性插值，指针和数字对得上
static float kmh_angle(float v)
{
    int i = LV_CLAMP(0, (int)(v / 20.0f), 8);
    return la[i] + (la[i + 1] - la[i]) * (v - 20.0f * i) / 20.0f;
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);

    // 刻度带两端是平头。
    lv_obj_t *band = uk_arc(p, BAND_R, BAND_W, BAND_START, BAND_END - BAND_START, C_BAND, C_BAND);
    lv_obj_set_style_arc_rounded(band, false, LV_PART_MAIN);
    int o = (int)lroundf(kmh_angle(150));
    lv_obj_t *red = uk_arc(p, BAND_R, BAND_W, o, BAND_END - o, C_ORANGE, C_ORANGE);
    lv_obj_set_style_arc_rounded(red, false, LV_PART_MAIN);

    static const uint8_t lr[] = {190, 190, 192, 193, 194, 193, 192, 191, 189, 188};
    for (int i = 0; i <= 9; i++) {
        char t[8];
        snprintf(t, sizeof t, "%d", i * 20);
        float a = la[i] * 3.14159265f / 180.0f;
        text_at(p, &font_ox5_21, C_LABEL, UK_C + (int)lroundf(lr[i] * cosf(a)),
                UK_C + (int)lroundf(lr[i] * sinf(a)), t);
    }

    s_needle = lv_line_create(p);
    lv_obj_set_style_line_width(s_needle, 6, 0);
    lv_obj_set_style_line_color(s_needle, lv_color_hex(C_NEEDLE), 0);
    lv_obj_set_style_line_rounded(s_needle, true, 0);

    scale_text(text_at(p, &font_cn_14, C_CAP, 412, 248, "车辆速度"), 281);

    s_speed = text_at(p, &font_jbi5_117, C_WHITE, 232, 219, "--");
    scale_text(text_at(p, &font_cn_14, C_CAP, 272, 284, "公里/小时"), 281);

    // 续航整组（数字 + 空格 + 公里）以 x=233 居中，数字位数变了 LVGL 按新宽度重新居中。
    s_range = uk_label(p, &font_cn_24, C_CAP, LV_ALIGN_CENTER, 0, 411 - UK_C);
    lv_label_set_text(s_range, "-- 公里");

    // 底部细弧：左端起，往右长。
    s_fuel = uk_arc(p, 224, 8, 68, 50, C_TRACK, C_GREEN);
    lv_arc_set_mode(s_fuel, LV_ARC_MODE_REVERSE);
    lv_obj_set_style_arc_rounded(s_fuel, false, LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_fuel, 5, LV_PART_MAIN);   // 底槽比绿条细
    lv_obj_set_style_arc_rounded(s_fuel, false, LV_PART_INDICATOR);
}

static void update(const ride_state_t *s)
{
    // 续航 km，没有数据「-- 公里」
    if (s->range_km >= 0) uk_text(s_range, "%d 公里", s->range_km);
    else uk_text(s_range, "-- 公里");
    bool ok = uk_speed_ok(s);
    uk_text(s_speed, ok ? "%d" : "--", uk_speed(s));
    uk_show(s_needle, ok);
    if (ok) {
        float a = kmh_angle(LV_CLAMP(0, uk_speed(s), MAX_KMH)) * 3.14159265f / 180.0f;
        s_pts[0] = (lv_point_precise_t){UK_C + NEEDLE_IN * cosf(a), UK_C + NEEDLE_IN * sinf(a)};
        s_pts[1] = (lv_point_precise_t){UK_C + NEEDLE_OUT * cosf(a), UK_C + NEEDLE_OUT * sinf(a)};
        lv_line_set_points(s_needle, s_pts, 2);
    }
    uk_arc_set(s_fuel, s->has_fuel ? s->fuel_pct * 10 : 0);
}

const dial_t dial_car_band = {"band", create, update, NULL, NULL, DIAL_MAIN};
