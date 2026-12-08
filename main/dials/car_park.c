// 汽车 · 蓝色夜间 P 档大字：深蓝底，青色发光外圈，上方「车内 27 °C」，中间大号档位，
// 下方续航和一段绿色弧。
// 档位读 gear（OBD PID 0xA4 只给数字档 1–9，P/R/N/D 标准 OBD 读不到），没有数据显示「--」。
// 续航没有数据时显示「--」。车内温度是估算值。
// 绿弧随油量/电量 fuel_pct 从左往右填；续航没有数据（显示「--」）或没有油量时不填，只剩暗色底槽。
// 右上外侧只做平滑蓝色光带（花纹质感要底图）。
#include <math.h>
#include <stdlib.h>
#include "uk.h"
#include "app.h"

#define C_BG        0x02061A
#define C_RING      0x24FFFF   // 外圈亮芯
#define C_RGLOW     0x00506E   // 外圈外侧光晕起点
#define C_IGLOW     0x00243C   // 圈内侧光带起点
#define C_IGLOW2    0x002C4C   // 左半圈内侧更亮的光带
#define C_TREAD     0x10A8F0   // 右上外侧蓝色光带
#define C_TREAD_OUT 0x064C96
#define C_TREAD_IN  0x18D8F0   // 光带内沿的青色
#define C_GGLOW     0x04502A   // 下半圈内侧暗绿光
#define C_TEXT      0xE2E3F0
#define C_P         0xF4F6FC
#define C_GREEN     0x23FFA4
#define C_GTRACK    0x06261C

enum {
    RING_CX = 232, RING_CY = 229, RING_R = 208, RING_W = 4,
    GLOW_IN = 44,                                       // 内侧光带宽
    GEAR_X = 235, GEAR_Y = 231,                         // 档位字中心（P 的墨迹框 202..276 × 178..285）
    BAR_R = 159, BAR_W = 7, BAR_L = 115, BAR_RT = 66,   // 绿弧：外半径、线宽、左端角、右端角
};

LV_FONT_DECLARE(font_mb_152);   // Montserrat Bold 152，0-9 - P R N D：字高约 106

static lv_obj_t *s_face, *s_temp, *s_range, *s_gear;
static int s_fill = -1;   // 0..1000

static uint32_t mix(uint32_t a, uint32_t b, int k)   // k: 0..256，0 = a
{
    int r = (((a >> 16) & 255) * (256 - k) + ((b >> 16) & 255) * k) >> 8;
    int g = (((a >> 8) & 255) * (256 - k) + ((b >> 8) & 255) * k) >> 8;
    int bl = ((a & 255) * (256 - k) + (b & 255) * k) >> 8;
    return (uint32_t)(r << 16 | g << 8 | bl);
}

static void arc_opa(lv_layer_t *layer, int cx, int cy, int r, int w, int a0, int a1, uint32_t c, bool round, lv_opa_t opa)
{
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.color = lv_color_hex(c);
    d.opa = opa;
    d.center = (lv_point_t){cx, cy};
    d.radius = r;
    d.width = w;
    d.start_angle = a0;
    d.end_angle = a1;
    d.rounded = round;
    lv_draw_arc(layer, &d);
}

static void arc(lv_layer_t *layer, int cx, int cy, int r, int w, int a0, int a1, uint32_t c, bool round)
{
    arc_opa(layer, cx, cy, r, w, a0, a1, c, round, LV_OPA_COVER);
}

// 一段弧带，两端各 fade 度按透明度渐隐（1° 一段），叠在别的光带上也不会压出暗缝
static void band(lv_layer_t *layer, int cx, int cy, int r, int w, int a0, int a1, int fade, uint32_t c)
{
    arc(layer, cx, cy, r, w, (a0 + fade) % 360, (a1 - fade) % 360, c, false);
    for (int i = 0; i < fade; i++) {
        lv_opa_t opa = (lv_opa_t)((fade - i) * 255 / (fade + 1));
        int lo = a0 + fade - i - 1, hi = a1 - fade + i;
        arc_opa(layer, cx, cy, r, w, (lo + 360) % 360, (lo + 1) % 360, c, false, opa);
        arc_opa(layer, cx, cy, r, w, hi % 360, (hi + 1) % 360, c, false, opa);
    }
}

static void draw_face(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    int x0 = a.x1, y0 = a.y1;
    int cx = x0 + RING_CX, cy = y0 + RING_CY;

    // 圈内侧光带：从外圈往里 GLOW_IN px 逐级变暗；左半圈更亮，下半圈偏绿
    for (int i = 0; i < GLOW_IN; i += 2)
        arc(layer, cx, cy, RING_R - RING_W - i, 3, 0, 360, mix(C_IGLOW, C_BG, i * 256 / GLOW_IN), false);
    for (int i = 0; i < GLOW_IN; i += 2)
        band(layer, cx, cy, RING_R - RING_W - i, 3, 150, 300, 30, mix(C_IGLOW2, C_BG, i * 256 / GLOW_IN));
    for (int i = 0; i < 30; i += 3)
        band(layer, x0 + UK_C, y0 + UK_C, BAR_R + 12 - i, 4, 55, 125, 20, mix(C_BG, C_GGLOW, 256 - abs(i - 15) * 256 / 16));
    // 右上外侧蓝色光带
    band(layer, cx, cy, 229, 4, 270, 420, 30, C_TREAD_OUT);
    band(layer, cx, cy, 225, 13, 270, 420, 30, C_TREAD);
    // 外圈亮芯；下半圈外侧一层暗光晕，左半圈往外加厚，左上再厚一层
    for (int i = 0; i < 10; i += 2)
        arc(layer, cx, cy, RING_R + 2 + i, 3, 40, 230, mix(C_RGLOW, C_BG, i * 256 / 10), false);
    arc(layer, cx, cy, RING_R + 1, RING_W + 2, 0, 360, mix(C_RING, C_RGLOW, 140), false);
    band(layer, cx, cy, 213, 8, 160, 320, 20, C_RING);
    band(layer, cx, cy, 222, 12, 195, 305, 20, C_RING);
    band(layer, cx, cy, 221, 7, 280, 345, 20, C_TREAD_IN);
    arc(layer, cx, cy, RING_R, RING_W, 0, 360, C_RING, false);

    // 绿弧：暗底槽 + 从左端起按油量填
    arc(layer, x0 + UK_C, y0 + UK_C, BAR_R, BAR_W, BAR_RT, BAR_L, C_GTRACK, true);
    if (s_fill > 0) {
        int from = BAR_L - (BAR_L - BAR_RT) * s_fill / 1000;
        if (from < BAR_L) arc(layer, x0 + UK_C, y0 + UK_C, BAR_R, BAR_W, from, BAR_L, C_GREEN, true);
    }
}

static lv_obj_t *label_at(lv_obj_t *p, const lv_font_t *font, uint32_t color, int x, int y, const char *text)
{
    lv_obj_t *l = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, text);
    return l;
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_CENTER, 0, 0);
    s_face = lv_obj_create(p);
    lv_obj_remove_style_all(s_face);
    lv_obj_set_size(s_face, UK_W, UK_W);
    lv_obj_set_pos(s_face, 0, 0);
    lv_obj_add_event_cb(s_face, draw_face, LV_EVENT_DRAW_MAIN, NULL);

    // 车内温度：「车内」、数字、「°C」三段
    label_at(p, &font_cnb_20, C_TEXT, 207, 135, "车内");
    s_temp = label_at(p, &font_cnb_20, C_TEXT, 251, 135, "--");
    label_at(p, &font_cnb_20, C_TEXT, 280, 135, "°C");

    s_gear = label_at(p, &font_mb_152, C_P, GEAR_X, GEAR_Y, "--");

    // 续航：数字右对齐到 x=236，km 从 x=240 起；字高放大到 110%
    s_range = uk_label(p, &font_cnb_20, C_TEXT, LV_ALIGN_RIGHT_MID, 236 - UK_W, 361 - UK_C);
    lv_obj_t *km = uk_label(p, &font_cnb_20, C_TEXT, LV_ALIGN_LEFT_MID, 240, 361 - UK_C);
    lv_label_set_text(km, "km");
    lv_obj_set_style_transform_pivot_x(s_range, lv_pct(100), 0);
    lv_obj_set_style_transform_pivot_y(s_range, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(s_range, 281, 0);
    lv_obj_set_style_transform_pivot_x(km, 0, 0);
    lv_obj_set_style_transform_pivot_y(km, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(km, 281, 0);
}

static void update(const ride_state_t *s)
{
    // 续航 km，没有数据「--」
    if (s->range_km >= 0) uk_text(s_range, "%d", s->range_km);
    else uk_text(s_range, "--");
    // 绿弧跟着续航那行：续航是「--」时不填进度
    int fill = (s->range_km >= 0 && s->obd_connected && s->has_fuel) ? LV_CLAMP(0, s->fuel_pct, 100) * 10 : 0;
    if (fill != s_fill) {
        s_fill = fill;
        lv_obj_invalidate(s_face);
    }
    int cabin = 0;
    bool cabin_ok = ride_cabin_c(s, &cabin);   // 车内温度（估算）；设置键 ctmp = 1 时是 OBD 车外温度
    uk_text(s_temp, cabin_ok ? "%d" : "--", cabin);
    if (s->obd_connected && s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
}

const dial_t dial_car_park = {"park", create, update, NULL, NULL, DIAL_MAIN};
