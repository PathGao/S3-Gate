// 汽车 · 白色 0–6 刻度车速绿弧
// 0–6 刻度当转速（×1000 rpm），内圈红色短弧标在当前转速处。底部绿弧是装饰。
#include "uk.h"
#include "app.h"
#include <math.h>

#define C_BG     0x171A24
#define C_WHITE  0xF2F0F6
#define C_MINOR  0x8A8A8A
#define C_GREEN  0x20FFAA
#define C_DOT    0x1CF462
#define C_YELLOW 0xF0E08A
#define C_RED    0xA03C5C
#define C_HAZE   0x2E1A2C
#define C_PINK   0xFAEEF6

enum {
    SCALE_START = 135, SCALE_SWEEP = 270, MAX_RPM = 6000,
    TICK_R = 220, LABEL_R = 176,
    RED_R = 151, RED_W = 12, RED_SPAN = 51,
};

static lv_obj_t *s_speed, *s_haze, *s_red, *s_red_core;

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

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    // 车速后面一团淡淡的紫光：用一个圆的阴影羽化出来，没有分层的硬边。
    lv_obj_t *glow = uk_dot(p, 40, 0x2C2640, LV_ALIGN_CENTER, -3, -2);
    lv_obj_set_style_shadow_color(glow, lv_color_hex(0x2C2640), 0);
    lv_obj_set_style_shadow_width(glow, 150, 0);
    lv_obj_set_style_shadow_spread(glow, 10, 0);
    lv_obj_set_style_shadow_opa(glow, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(glow, LV_OPA_TRANSP, 0);

    // 外圈：每 4.5° 一根灰短刻度，每 45° 一根白长刻度。
    uk_ticks(p, TICK_R, SCALE_START, SCALE_SWEEP, 60, 10, 18, 28, 5, 7,
             C_MINOR, C_WHITE, -1, 0);
    static const char *const n[] = {"0", "1", "2", "3", "4", "5", "6"};
    for (int i = 0; i < 7; i++) {
        float a = (SCALE_START + SCALE_SWEEP * i / 6.0f) * 3.14159265f / 180.0f;
        scale_text(text_at(p, &font_mb_44, C_WHITE, UK_C + (int)lroundf(LABEL_R * cosf(a)),
                           UK_C + 1 + (int)lroundf(LABEL_R * sinf(a)), n[i]), 256);
    }

    // 底部绿弧，末端一小段白。
    lv_obj_t *g = uk_arc(p, 217, 15, 72, 24, C_GREEN, C_GREEN);
    lv_obj_set_style_arc_rounded(g, true, LV_PART_MAIN);
    lv_obj_t *w = uk_arc(p, 217, 15, 54, 18, C_WHITE, C_WHITE);
    lv_obj_set_style_arc_rounded(w, true, LV_PART_MAIN);

    // 转速标：淡红光晕、红边、粉白芯三层短弧。
    s_haze = uk_arc(p, RED_R + 4, RED_W + 8, 0, RED_SPAN, C_HAZE, C_HAZE);
    lv_obj_set_style_arc_rounded(s_haze, true, LV_PART_MAIN);
    s_red = uk_arc(p, RED_R, RED_W, 0, RED_SPAN, C_RED, C_RED);
    lv_obj_set_style_arc_rounded(s_red, true, LV_PART_MAIN);
    s_red_core = uk_arc(p, RED_R - 2, 8, 0, RED_SPAN, C_PINK, C_PINK);
    lv_obj_set_style_arc_rounded(s_red_core, true, LV_PART_MAIN);

    uk_dot(p, 11, C_DOT, LV_ALIGN_CENTER, -2, -100);
    uk_dot(p, 5, C_WHITE, LV_ALIGN_CENTER, -57, 111);

    s_speed = text_at(p, &font_mb_120, C_WHITE, UK_C - 3, UK_C + 1, "--");
    scale_text(s_speed, 281);
    text_at(p, &font_mb_20, C_YELLOW, UK_C - 3, UK_C + 70, "KM/H");
}

static void place_marker(lv_obj_t *a, int center)
{
    lv_arc_set_bg_angles(a, center - RED_SPAN / 2, center + RED_SPAN / 2);
}

static void update(const ride_state_t *s)
{
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
    bool on = s->obd_connected;
    uk_show(s_haze, on);
    uk_show(s_red, on);
    uk_show(s_red_core, on);
    if (on) {
        int rpm = LV_CLAMP(0, s->rpm, MAX_RPM);
        int c = SCALE_START + SCALE_SWEEP * rpm / MAX_RPM;
        place_marker(s_haze, c);
        place_marker(s_red, c);
        place_marker(s_red_core, c);
    }
}

const dial_t dial_car_sixscale = {"sixscale", create, update, NULL, NULL, DIAL_MAIN};
