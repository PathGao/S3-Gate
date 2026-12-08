// 汽车 · 活力橙粗弧
// 0–6 刻度当转速（×1000 rpm），左侧橙黄粗弧从 0 填到当前转速，盖住下面的刻度。
// 底部绿白细弧和绿色灯光图标是装饰（没有灯光数据）。
#include "uk.h"
#include "app.h"
#include <math.h>

#define C_BG     0x121417
#define C_WHITE  0xF2F3F6
#define C_TICK   0xE6E8EC
#define C_ARC    0xFCEA68
#define C_PALE   0xFFF4C4
#define C_AMBER  0xF8E6C6
#define C_ICON   0x48D47A

enum {
    SCALE_START = 135, SCALE_SWEEP = 270, MAX_RPM = 6000,
    TICK_R = 215, LABEL_R = 177,
    ARC_R = 216, ARC_W = 59,
};

static lv_obj_t *s_speed, *s_arc;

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

    // 外圈：每 4.5° 一根白短刻度，每 45° 一根长刻度。
    uk_ticks(p, TICK_R, SCALE_START, SCALE_SWEEP, 60, 10, 11, 22, 3, 5,
             C_TICK, C_WHITE, -1, 0);

    // 转速粗弧：平头，盖住刻度。
    s_arc = uk_arc(p, ARC_R, ARC_W, SCALE_START, SCALE_SWEEP, C_BG, C_ARC);
    lv_obj_set_style_arc_opa(s_arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(s_arc, false, LV_PART_INDICATOR);
    // 「1」的长刻度浮在粗弧上，淡黄色。
    uk_ticks(p, TICK_R, 180, 0, 0, 1, 22, 22, 5, 5, C_PALE, C_PALE, -1, 0);

    static const char *const n[] = {"0", "1", "2", "3", "4", "5", "6"};
    for (int i = 0; i < 7; i++) {
        float a = (SCALE_START + SCALE_SWEEP * i / 6.0f) * 3.14159265f / 180.0f;
        text_at(p, &font_mb_44, i == 1 ? C_PALE : C_WHITE,
                UK_C + (int)lroundf(LABEL_R * cosf(a)),
                UK_C + 1 + (int)lroundf(LABEL_R * sinf(a)), n[i]);
    }

    // 底部细弧：左端浅薄荷绿，往右渐白。分四段拼。
    static const uint32_t g[] = {0xC4F4DA, 0xD6F9E8, 0xE6FBF2, 0xF6F4FA};
    for (int i = 0; i < 4; i++) {
        lv_obj_t *a = uk_arc(p, 217, 9, 130 - (i + 1) * 70 / 4, 70 / 4 + 1, g[i], g[i]);
        lv_obj_set_style_arc_rounded(a, i == 0 || i == 3, LV_PART_MAIN);
    }

    // 绿色近光灯图标：三道横线 + D。
    for (int i = 0; i < 3; i++)
        uk_box(p, 7, 2, 0, C_ICON, 0, LV_ALIGN_CENTER, -2, -100 - 6 + i * 6);
    scale_text(text_at(p, &font_mb_28, C_ICON, UK_C + 11, UK_C - 99, "D"), 231);

    s_speed = text_at(p, &font_mb_120, C_WHITE, UK_C - 6, UK_C - 1, "--");
    scale_text(s_speed, 262);
    text_at(p, &font_mb_20, C_AMBER, UK_C - 10, UK_C + 68, "KM/H");
}

static void update(const ride_state_t *s)
{
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
    // 车不支持转速（has_rpm 为假）时弧不走
    int rpm = s->obd_connected && s->has_rpm ? LV_CLAMP(0, s->rpm, MAX_RPM) : 0;
    uk_arc_set(s_arc, rpm * 1000 / MAX_RPM);
}

const dial_t dial_car_orangearc = {"orangearc", create, update, NULL, NULL, DIAL_MAIN};
