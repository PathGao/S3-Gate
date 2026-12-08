// 汽车 · 绿色粗环：外圈绿色粗环印 0–300 刻度数字，底部一段灰带放续航，
// 里圈一圈细密刻度，中间时间、km/h 和大号车速。
#include <time.h>
#include "uk.h"
#include "app.h"
#include "sys.h"
static lv_obj_t *s_range;

#define C_BG     0x020706
#define C_GREEN  0x2FFF7F
#define C_GREY   0x33313E
#define C_NUM    0x004812
#define C_TICK   0x74BA96
#define C_WHITE  0xF7F7FB
#define C_UNIT   0x68B892
#define C_SPEED  0xC3B7D8

enum {
    BAND_R = 233, BAND_W = 58,
    GREEN_START = 136, GREEN_SWEEP = 270,
    TICK_R = 169, TICK_LEN = 15,
};

static lv_obj_t *s_time, *s_speed;

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *font, uint32_t color, int x, int y, const char *text)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(label, text);
    return label;
}

// 等比缩放，只许 90%–110%。
static void scale_text(lv_obj_t *label, int scale)
{
    lv_obj_set_style_transform_pivot_x(label, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(label, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(label, LV_CLAMP(231, scale, 281), 0);
}

static lv_obj_t *band(lv_obj_t *p, int start, int sweep, uint32_t c)
{
    lv_obj_t *a = uk_arc(p, BAND_R, BAND_W, start, sweep, c, c);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_INDICATOR);
    return a;
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_CENTER, 0, 0);
    band(p, GREEN_START, GREEN_SWEEP, C_GREEN);
    band(p, GREEN_START + GREEN_SWEEP - 360, 360 - GREEN_SWEEP, C_GREY);

    // 0–300 每 50 一个数字，正立摆放；0 和 300 让开绿带两端，往里收
    static const struct { const char *t; int x, y; } nums[] = {
        {"0", 61, 354}, {"50", 30, 240}, {"100", 89, 90}, {"150", 235, 30},
        {"200", 377, 90}, {"250", 436, 240}, {"300", 398, 366},
    };
    for (unsigned i = 0; i < sizeof nums / sizeof nums[0]; i++)
        text_at(p, &font_cn_32, C_NUM, nums[i].x, nums[i].y, nums[i].t);

    // 细密刻度：每 2° 一根，长短一样
    uk_ticks(p, TICK_R, 138, 268, 134, 1000, TICK_LEN, TICK_LEN, 3, 3, C_TICK, C_TICK, -1, 0);

    // 底部白弧
    lv_obj_t *arc = uk_arc(p, 173, 10, 56, 71, C_WHITE, C_WHITE);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_MAIN);

    s_time = text_at(p, &font_ms6_48, C_WHITE, 233, 173, "--:--");
    text_at(p, &font_cnb_24, C_UNIT, 230, 246, "km/h");
    s_speed = text_at(p, &font_mb_120, C_SPEED, 232, 318, "--");
    scale_text(s_speed, 231);
    s_range = text_at(p, &font_cnb_32, C_WHITE, 228, 438, "-- km");   // 续航
}

static void update(const ride_state_t *s)
{
    // 续航 km，没有数据「-- km」
    if (s->range_km >= 0) uk_text(s_range, "%d km", s->range_km);
    else uk_text(s_range, "-- km");
    struct tm now;
    if (sys_clock(&now)) uk_text(s_time, "%d:%02d", now.tm_hour, now.tm_min);
    else uk_text(s_time, "--:--");
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
}

const dial_t dial_car_thickgreen = {"thickgreen", create, update, NULL, NULL, DIAL_MAIN};
