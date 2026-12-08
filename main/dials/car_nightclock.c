// 汽车 · 蓝夜间指针时钟：1–12 数字、120 道刻度、青色发光外环、红秒针
#include <math.h>
#include "uk.h"
#include "app.h"
#include "sys.h"

#define C_FACE    0x0C0A26
#define C_RING    0x1AF8F6
#define C_RING_HI 0xC8FCFA
#define C_RING_LO 0x0A607A
#define C_TICK    0xDCE2EE
#define C_TICK_R  0xA0157A
#define C_NUM     0xF4F0FC
#define C_HAND    0xF8F2FF
#define C_SEC     0xE8005E
#define C_CAP     0xE80880
#define C_SLOT    0xA88AA8

enum {
    // 120 道：整点短粗块、整分短划、半分小点
    TICK_R = 170, TICK_LEN_H = 10, TICK_LEN = 8, TICK_LEN_DOT = 3,
    TICK_W_H = 4, TICK_W = 3,
    RED_TICKS = 12,          // 12 点到 6 分这一段是紫红色
    NUM_R = 128,
    HOUR_LEN = 98, HOUR_W = 15,
    MIN_LEN = 144, MIN_W = 15, SLOT_FROM = 30, SLOT_TO = 8, SLOT_W = 3,
    SEC_LEN = 147, SEC_TAIL = 40, SEC_W = 7,
    GLOW_LAYERS = 8,
    CAP_R = 19, CAP_IN_R = 11,
};

static lv_obj_t *s_face, *s_none;
static int s_h = -1, s_m = -1, s_s = -1;   // -1：没对过时，不画指针

static void line(lv_layer_t *layer, float x1, float y1, float x2, float y2,
                 int w, uint32_t c, bool round)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1.x = lroundf(x1);
    d.p1.y = lroundf(y1);
    d.p2.x = lroundf(x2);
    d.p2.y = lroundf(y2);
    d.width = w;
    d.color = lv_color_hex(c);
    d.round_start = d.round_end = round;
    lv_draw_line(layer, &d);
}

// deg：0° 在 12 点，顺时针
static void hand(lv_layer_t *layer, float cx, float cy, float deg, int len, int tail,
                 int w, uint32_t c)
{
    float a = (deg - 90) * 3.14159265f / 180.0f;
    float dx = cosf(a), dy = sinf(a);
    line(layer, cx - tail * dx, cy - tail * dy, cx + len * dx, cy + len * dy, w, c, true);
}

// 时针、分针靠尖的一段夜光槽
static void slot(lv_layer_t *layer, float cx, float cy, float deg, int len)
{
    float a = (deg - 90) * 3.14159265f / 180.0f;
    float dx = cosf(a), dy = sinf(a);
    line(layer, cx + (len - SLOT_FROM) * dx, cy + (len - SLOT_FROM) * dy,
         cx + (len - SLOT_TO) * dx, cy + (len - SLOT_TO) * dy, SLOT_W, C_SLOT, true);
}

static void disc(lv_layer_t *layer, float cx, float cy, int r, uint32_t c)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(c);
    d.radius = LV_RADIUS_CIRCLE;
    lv_area_t a = {lroundf(cx) - r, lroundf(cy) - r, lroundf(cx) + r, lroundf(cy) + r};
    lv_draw_rect(layer, &d, &a);
}

static void face_draw(lv_event_t *e)
{
    lv_area_t b;
    lv_obj_get_coords(lv_event_get_target(e), &b);
    lv_layer_t *layer = lv_event_get_layer(e);
    float cx = b.x1 + UK_C, cy = b.y1 + UK_C;

    for (int i = 0; i < 120; i++) {
        bool hour = i % 10 == 0, minute = i % 2 == 0;
        int len = hour ? TICK_LEN_H : minute ? TICK_LEN : TICK_LEN_DOT;
        float a = (i * 3 - 90) * 3.14159265f / 180.0f;
        float dx = cosf(a), dy = sinf(a);
        line(layer, cx + (TICK_R - len) * dx, cy + (TICK_R - len) * dy,
             cx + TICK_R * dx, cy + TICK_R * dy, hour ? TICK_W_H : TICK_W,
             i <= RED_TICKS ? C_TICK_R : C_TICK, false);
    }

    if (s_h < 0) return;
    float hd = (s_h % 12) * 30 + s_m * 0.5f, md = s_m * 6 + s_s * 0.1f;
    hand(layer, cx, cy, hd, HOUR_LEN, 0, HOUR_W, C_HAND);
    slot(layer, cx, cy, hd, HOUR_LEN);
    hand(layer, cx, cy, md, MIN_LEN, 0, MIN_W, C_HAND);
    slot(layer, cx, cy, md, MIN_LEN);
    disc(layer, cx, cy, CAP_R, C_HAND);
    hand(layer, cx, cy, s_s * 6, SEC_LEN, SEC_TAIL, SEC_W, C_SEC);
    disc(layer, cx, cy, CAP_IN_R, C_CAP);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_FACE, 0, LV_ALIGN_CENTER, 0, 0);

    // 外环往里的蓝色辉光：上半圈亮、下半圈暗。
    // 叠 8 层，越亮的层越短、都以 12 点为中心，层间只差一点亮度，看不出接缝
    static const uint32_t dim[5] = {0x0A2440, 0x05162E, 0x071228, 0x090D25, 0x0B0B25};
    static const uint32_t lit[5] = {0x0E5A8C, 0x084886, 0x083A68, 0x052F58, 0x042A4C};
    static const int half[GLOW_LAYERS] = {180, 145, 125, 110, 97, 85, 73, 60};
    for (int k = 0; k < GLOW_LAYERS; k++) {
        // 径向也插值：每 4 px 一圈，避免 8 px 一档的色阶
        for (int j = 0; j < 10; j++) {
            int i = j / 2, f = j % 2 ? 128 : 0;
            lv_color_t d = lv_color_mix(lv_color_hex(dim[LV_MIN(i + 1, 4)]), lv_color_hex(dim[i]), f);
            lv_color_t l = lv_color_mix(lv_color_hex(lit[LV_MIN(i + 1, 4)]), lv_color_hex(lit[i]), f);
            uint32_t hex = lv_color_to_u32(lv_color_mix(l, d, 255 * k / (GLOW_LAYERS - 1))) & 0xFFFFFF;
            lv_obj_t *a = uk_arc(p, 212 - 4 * j, 4, 270 - half[k], 2 * half[k], hex, hex);
            lv_obj_set_style_arc_rounded(a, false, LV_PART_MAIN);
        }
    }
    uk_arc(p, 233, 4, 0, 360, C_RING_LO, C_RING_LO);
    uk_arc(p, 229, 17, 0, 360, C_RING, C_RING);
    uk_arc(p, 215, 3, 0, 360, C_RING_HI, C_RING_HI);

    static const char *const num[] = {"12", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11"};
    for (int i = 0; i < 12; i++) {
        float a = (i * 30 - 90) * 3.14159265f / 180.0f;
        // 「10」比圆周往里 4 px
        lv_obj_t *l = uk_label(p, &font_nsb_38, C_NUM, LV_ALIGN_CENTER,
                               (i == 10 ? 4 : 0) + (int)lroundf(NUM_R * cosf(a)),
                               2 + (int)lroundf(NUM_R * sinf(a)));
        lv_label_set_text(l, num[i]);
        // Noto Sans SC Bold 38：数字高 28，不缩放
    }

    s_face = lv_obj_create(p);
    lv_obj_remove_style_all(s_face);
    lv_obj_remove_flag(s_face, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_face, UK_W, UK_W);
    lv_obj_center(s_face);
    lv_obj_add_event_cb(s_face, face_draw, LV_EVENT_DRAW_MAIN, NULL);

    // 没对过时：不画指针，表心上方显示「--」
    s_none = uk_label(p, &font_cnb_32, C_NUM, LV_ALIGN_CENTER, 0, -50);
    lv_label_set_text(s_none, "--");
    uk_show(s_none, false);
}

static void update(const ride_state_t *s)
{
    (void)s;
    struct tm now = {0};
    int h = -1, m = -1, sec = -1;
    if (sys_clock(&now)) {
        h = now.tm_hour;
        m = now.tm_min;
        sec = now.tm_sec;
    }
    uk_show(s_none, h < 0);
    if (h == s_h && m == s_m && sec == s_s) return;
    s_h = h;
    s_m = m;
    s_s = sec;
    lv_obj_invalidate(s_face);
}

const dial_t dial_car_nightclock = {"nightclock", create, update, NULL, NULL, DIAL_MAIN};
