// 汽车 · 蓝色粗弧车速：左半圈到 3 点钟的蓝色粗弧随车速（0–120 km/h），中间大字车速，底部续航和绿色短弧。
// 续航没有数据时显示「--」；绿色短弧随油量/电量 fuel_pct。弧尾的状态字没有数据，显示「--」。
#include "uk.h"
#include "app.h"

#define C_BG     0x090D1C
#define C_DISK   0x121427
#define C_BLUE   0x0442F8
#define C_TRACK  0x0E1636
#define C_TEXT   0xFEFCFE
#define C_GREY   0x6E6E80
#define C_GREEN  0x3FBF6E
#define C_GREEN_OFF 0x15301F

enum { ARC_R = 223, ARC_W = 74, ARC_START = 155, ARC_SWEEP = 205, MAX_KMH = 120,
       RANGE_R = 241, KM_X = 244, RANGE_Y = 390 };

static lv_obj_t *s_arc, *s_speed, *s_range, *s_green;

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *font, uint32_t color,
                         int x, int y, const char *text)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(label, text);
    return label;
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    uk_box(p, 2 * (ARC_R - ARC_W), 2 * (ARC_R - ARC_W), LV_RADIUS_CIRCLE, C_DISK, 0, LV_ALIGN_CENTER, 0, 0);

    s_arc = uk_arc(p, ARC_R, ARC_W, ARC_START, ARC_SWEEP, C_TRACK, C_BLUE);
    lv_obj_set_style_arc_rounded(s_arc, false, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(s_arc, false, LV_PART_INDICATOR);

    s_speed = text_at(p, &font_mbi_128, C_TEXT, 236, 219, "--");
    lv_obj_t *unit = text_at(p, &font_mbi_20, C_TEXT, 280, 286, "km/h");
    lv_obj_set_style_text_letter_space(unit, 2, 0);
    text_at(p, &font_cnb_12, C_GREY, 413, 236, "--");

    // 续航：数字右对齐，「km」单独放在固定位置，数字位数变了 km 不动
    s_range = uk_label(p, &font_mbi_40, C_TEXT, LV_ALIGN_TOP_RIGHT, -(UK_W - RANGE_R), RANGE_Y);
    lv_label_set_text(s_range, "--");
    uk_label(p, &font_mbi_40, C_TEXT, LV_ALIGN_TOP_LEFT, KM_X, RANGE_Y);
    lv_label_set_text(lv_obj_get_child(p, -1), "km");
    s_green = uk_arc(p, 213, 8, 79, 34, C_GREEN_OFF, C_GREEN);
    lv_arc_set_mode(s_green, LV_ARC_MODE_REVERSE);   // 从左端往右填
}

static void update(const ride_state_t *s)
{
    // 续航 km，没有数据「--」
    if (s->range_km >= 0) uk_text(s_range, "%d", s->range_km);
    else uk_text(s_range, "--");
    bool ok = uk_speed_ok(s);
    int v = uk_speed(s);
    uk_text(s_speed, ok ? "%d" : "--", v);
    uk_arc_set(s_arc, ok ? LV_CLAMP(0, v, MAX_KMH) * 1000 / MAX_KMH : 0);
    uk_arc_set(s_green, (s->obd_connected && s->has_fuel) ? LV_CLAMP(0, s->fuel_pct, 100) * 10 : 0);
}

const dial_t dial_car_bluearc = {"bluearc", create, update, NULL, NULL, DIAL_MAIN};
