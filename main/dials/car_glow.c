// 汽车 · 红色辉光车速：中央红色辉光圆里放大号车速，右上白短弧指档位，底部绿弧是油量/电量，下面是续航
#include "uk.h"
#include "app.h"

#define C_BG     0x221E2C
#define C_WHITE  0xFFFFFF
#define C_TEXT   0xF4F0F6
#define C_LAMP   0x4A3440    // 车灯指示（没有车灯数据，按熄灭画）
#define C_FUEL   0xB4FAAE    // 底弧：油量/电量
#define C_TRACK  0x3A3442    // 底弧没填满的部分

enum { GLOW_X = 240, GLOW_Y = 240, ARC_R = 227, ARC_W = 13, ARC_START = 45, ARC_SWEEP = 90 };

// 辉光：从外到里一圈圈实心圆，颜色逐 10 px 变化
static const struct { int r; uint32_t c; } GLOW[] = {
    {185, 0x241E2D}, {175, 0x2E1D2E}, {165, 0x3F1E31}, {155, 0x5A1F35}, {145, 0x7A2038}, {135, 0x99213A},
    {125, 0xB7223B}, {115, 0xCF233C}, {105, 0xDF2939}, {95, 0xE63832}, {85, 0xE94630}, {75, 0xEC5A34},
    {65, 0xF27A3E}, {55, 0xF29C4E}, {45, 0xF0BC5C}, {35, 0xF1D16C}, {25, 0xF4E37E}, {15, 0xF6EC90},
};

static lv_obj_t *s_speed, *s_arc, *s_gear, *s_gear_arc, *s_range;

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, t);
    return l;
}

static void box_at(lv_obj_t *p, int x, int y, int w, int h, int radius, uint32_t c)
{
    uk_box(p, w, h, radius, c, 0, LV_ALIGN_TOP_LEFT, x, y);
}

// 车灯图标：左侧三道横线 + 灯罩；both 为真时右侧也有三道横线（雾灯）
static void lamp(lv_obj_t *p, int x, int y, bool both)
{
    for (int i = 0; i < 3; i++) box_at(p, x, y + 3 + i * 7, 13, 3, 1, C_LAMP);
    box_at(p, x + 15, y, 14, 24, 7, C_LAMP);
    if (both)
        for (int i = 0; i < 3; i++) box_at(p, x + 31, y + 3 + i * 7, 13, 3, 1, C_LAMP);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    // 相邻取样点之间每 2 px 插一圈，减少色阶
    int n = sizeof GLOW / sizeof GLOW[0];
    for (int i = 0; i < n; i++) {
        int r0 = GLOW[i].r, r1 = i + 1 < n ? GLOW[i + 1].r : 0;
        for (int r = r0; r > r1; r -= 2) {
            uint32_t a = GLOW[i].c, b = i + 1 < n ? GLOW[i + 1].c : 0xF7F193, c = 0;
            for (int sh = 0; sh <= 16; sh += 8) {
                int ca = (a >> sh) & 0xFF, cb = (b >> sh) & 0xFF;
                c |= (uint32_t)(ca + (cb - ca) * (r0 - r) / (r0 - r1)) << sh;
            }
            uk_dot(p, r, c, LV_ALIGN_CENTER, GLOW_X - UK_C, GLOW_Y - UK_C);
        }
    }

    // 档位字母；上方白色短弧指档位：R 在左，P、N 在中，D（和手动挡数字档）在右。没有档位数据不画
    s_gear = text_at(p, &font_mb_44, C_WHITE, 243, 45, "--");
    s_gear_arc = uk_arc(p, 231, 10, 288, 20, C_WHITE, C_WHITE);
    lv_obj_set_style_arc_rounded(s_gear_arc, true, LV_PART_MAIN);
    uk_show(s_gear_arc, false);

    // 车灯指示：近光、示宽、雾灯
    lamp(p, 166, 106, false);
    lamp(p, 224, 106, false);
    lamp(p, 276, 106, true);

    s_speed = text_at(p, &font_mxb_170, C_WHITE, 236, 232, "--");

    lv_obj_t *unit = text_at(p, &font_cnk_16, C_TEXT, 232, 342, "km/h");
    lv_obj_set_style_text_letter_space(unit, 6, 0);

    // 底部弧：油量/电量，从左端往右填，两端圆头。没有数据只剩暗底
    s_arc = uk_arc(p, ARC_R, ARC_W, ARC_START, ARC_SWEEP, C_TRACK, C_FUEL);
    lv_arc_set_mode(s_arc, LV_ARC_MODE_REVERSE);
    lv_obj_set_style_arc_rounded(s_arc, true, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(s_arc, true, LV_PART_INDICATOR);

    // 续航 km
    s_range = text_at(p, &font_mb_28, C_WHITE, 228, 419, "--km");
}

static void update(const ride_state_t *s)
{
    bool ok = uk_speed_ok(s);
    int v = uk_speed(s);
    uk_text(s_speed, ok ? "%d" : "--", v);

    char g = s->gear;
    if (g) uk_text(s_gear, "%c", g);
    else uk_text(s_gear, "--");
    uk_show(s_gear_arc, g != 0);
    if (g) lv_arc_set_rotation(s_gear_arc, g == 'R' ? 232 : g == 'P' || g == 'N' ? 260 : 288);

    bool fuel = s->obd_connected && s->has_fuel;
    uk_arc_set(s_arc, fuel ? LV_CLAMP(0, s->fuel_pct, 100) * 10 : 0);
    int km = s->range_km;
    if (km >= 0) uk_text(s_range, "%dkm", km);
    else uk_text(s_range, "--km");
}

const dial_t dial_car_glow = {"glow", create, update, NULL, NULL, DIAL_MAIN};
