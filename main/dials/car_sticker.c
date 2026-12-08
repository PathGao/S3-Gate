// 汽车 · 卡通贴图刻度弧：0–240 细刻度弧（左下 0 顺时针到右下 240），蓝色车速填充，顶部车速，中央贴图位，档位和油量。
// 中央卡通贴图需要底图，先留空。档位没有数据时显示「--」。
#include <math.h>
#include "uk.h"
#include "app.h"
static lv_obj_t *s_gear;

#define C_BG     0x000000
#define C_TRACK  0x5C5456
#define C_BLUE   0x2E92E4
#define C_CAP    0xD8E4F4
#define C_TICK   0xE8E8E8
#define C_LABEL  0xC0C6C2
#define C_WHITE  0xFAFDFB
#define C_UNIT   0x647270
#define C_BAR    0x1F2C2C
#define C_GREEN  0x6FA864
#define C_PCT    0x647270

enum {
    START = 119, SWEEP = 301, MAX = 240,
    TRACK_R = 208, TRACK_W = 18,
    BLUE_R = 212, BLUE_W = 23,
    LABEL_R = 175,
};

static lv_obj_t *s_speed, *s_blue, *s_cap, *s_fuel, *s_pct;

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

static lv_obj_t *band(lv_obj_t *p, int r, int w, int start, int sweep, uint32_t c)
{
    lv_obj_t *a = uk_arc(p, r, w, start, sweep, c, c);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_INDICATOR);
    return a;
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);

    // 刻度弧和车速填充（填充比底弧宽，盖住底弧）
    band(p, TRACK_R, TRACK_W, START, SWEEP, C_TRACK);
    s_blue = band(p, BLUE_R, BLUE_W, START, 1, C_BLUE);
    s_cap = band(p, BLUE_R, BLUE_W, START, 2, C_CAP);
    uk_show(s_blue, false);
    uk_show(s_cap, false);

    // 每 40 一根白刻度，横跨底弧；刻度数字在弧内侧
    uk_ticks(p, 207, START, SWEEP, MAX / 40, 1, 21, 21, 3, 3, C_TICK, C_TICK, -1, 0);
    for (int i = 0; i <= MAX / 40; i++) {
        float a = (START + (float)SWEEP * i * 40 / MAX) * 3.14159265f / 180.0f;
        char t[8];
        snprintf(t, sizeof t, "%d", i * 40);
        text_at(p, &font_ox5_21, C_LABEL, UK_C + (int)lroundf(LABEL_R * cosf(a)),
                UK_C + (int)lroundf(LABEL_R * sinf(a)), t);
    }

    // 车速和单位
    s_speed = text_at(p, &font_sw5_61, C_WHITE, 232, 100, "--");
    text_at(p, &font_sw_20, C_UNIT, 318, 114, "km/h");

    // 车速下面的两条暗条
    uk_box(p, 114, 10, 2, C_BAR, 0, LV_ALIGN_TOP_LEFT, 106, 138);
    uk_box(p, 114, 10, 2, C_BAR, 0, LV_ALIGN_TOP_LEFT, 250, 138);

    // 档位
    s_gear = text_at(p, &font_mb_70, C_WHITE, 226, 368, "--");

    // 油量
    // 油量数字右边沿固定在 x=229，和「%」的间距不随位数变
    // 油量数字比 Montserrat 窄高（「90」宽 28、高 20），用 Barlow Condensed Bold 30
    s_fuel = uk_label(p, &font_bc_30d, C_GREEN, LV_ALIGN_RIGHT_MID, 229 - UK_W, 420 - UK_C);
    lv_label_set_text(s_fuel, "--");
    lv_obj_set_style_transform_pivot_x(s_fuel, lv_pct(100), 0);
    lv_obj_set_style_transform_pivot_y(s_fuel, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(s_fuel, 243, 0);   // 95%，等比
    s_pct = text_at(p, &font_mb_28, C_PCT, 247, 420, "%");
    scale_text(s_pct, 230);
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    bool ok = uk_speed_ok(s);
    int v = ok ? uk_speed(s) : 0;
    uk_text(s_speed, ok ? "%d" : "--", v);
    // 三位数时整体左移，右边沿不超过 x=284，给 km/h 留空
    lv_point_t sz;
    lv_text_get_size(&sz, lv_label_get_text(s_speed), &font_sw5_61, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_obj_align(s_speed, LV_ALIGN_CENTER, LV_MIN(232, 284 - sz.x / 2) - UK_C, 100 - UK_C);

    int end = START + (int)lroundf((float)SWEEP * LV_CLAMP(0, v, MAX) / MAX);
    bool on = ok && v > 0;
    uk_show(s_blue, on);
    uk_show(s_cap, on);
    if (on) {
        // 蓝填充到车速处，末端一小段亮白
        int span = LV_MAX(end - START - 2, 1);
        lv_arc_set_bg_angles(s_blue, 0, span);
        lv_arc_set_rotation(s_cap, START + span);
        lv_arc_set_bg_angles(s_cap, 0, 2);
    }

    if (s->obd_connected && s->has_fuel) uk_text(s_fuel, "%d", LV_CLAMP(0, s->fuel_pct, 100));
    else uk_text(s_fuel, "--");
}

const dial_t dial_car_sticker = {"sticker", create, update, NULL, NULL, DIAL_MAIN};
