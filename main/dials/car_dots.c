// 汽车 · 同心圆三彩点时钟：深色表面，外圈 12 根白色短刻度（3/6/9/12 点更粗），
// 中间三道细灰同心圆，每道上走一个彩点：中圈白色大点是时，内圈红点是分，外圈绿点是秒。
// 对应关系：白点在 336°、红点在 72°、绿点在 298°，正好是 11:12:50
// （时针 11 + 12/60 = 11.2 格 = 336°），三种颜色和三道圈只有这一种分法读得通。
#include <math.h>
#include "uk.h"
#include "app.h"
#include "sys.h"

#define C_FACE   0x1A1818
#define C_TICK   0xF8F4F4
#define C_RING   0x767476
#define C_HOUR   0xFEFEFD
#define C_MIN    0xE73A58
#define C_SEC    0x67FC73

enum {
    TICK_R0 = 161, TICK_R1 = 183, TICK_W = 6, TICK_W_MAJOR = 9,
    RING_W = 2,
    R_MIN = 55, R_HOUR = 95, R_SEC = 136,       // 三道圈的半径（线中心）
    D_HOUR = 42, D_MIN = 23, D_SEC = 30,         // 点的直径
};

static lv_obj_t *s_hour, *s_min, *s_sec, *s_none;

static float rad(float deg) { return deg * 3.14159265f / 180.0f; }

static void draw_face(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    float cx = a.x1 + UK_C, cy = a.y1 + UK_C;

    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = lv_color_hex(C_TICK);
    for (int i = 0; i < 12; i++) {
        float t = rad(i * 30);
        d.width = i % 3 == 0 ? TICK_W_MAJOR : TICK_W;
        d.p1 = (lv_point_precise_t){cx + TICK_R0 * cosf(t), cy + TICK_R0 * sinf(t)};
        d.p2 = (lv_point_precise_t){cx + TICK_R1 * cosf(t), cy + TICK_R1 * sinf(t)};
        lv_draw_line(layer, &d);
    }

    lv_draw_arc_dsc_t c;
    lv_draw_arc_dsc_init(&c);
    c.color = lv_color_hex(C_RING);
    c.center = (lv_point_t){(int)cx, (int)cy};
    c.width = RING_W;
    c.start_angle = 0;
    c.end_angle = 360;
    static const int r[3] = {R_MIN, R_HOUR, R_SEC};
    for (int i = 0; i < 3; i++) {
        c.radius = r[i] + RING_W / 2;
        lv_draw_arc(layer, &c);
    }
}

static lv_obj_t *dot(lv_obj_t *p, int d, uint32_t c)
{
    lv_obj_t *o = uk_box(p, d, d, LV_RADIUS_CIRCLE, c, 0, LV_ALIGN_CENTER, 0, 0);
    uk_show(o, false);
    return o;
}

// deg：从 12 点顺时针
static void dot_set(lv_obj_t *o, int r, float deg)
{
    float t = rad(deg - 90);
    lv_obj_align(o, LV_ALIGN_CENTER, (int)lroundf(r * cosf(t)), (int)lroundf(r * sinf(t)));
    uk_show(o, true);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_FACE, 0, LV_ALIGN_CENTER, 0, 0);
    lv_obj_t *face = lv_obj_create(p);
    lv_obj_remove_style_all(face);
    lv_obj_set_size(face, UK_W, UK_W);
    lv_obj_set_pos(face, 0, 0);
    lv_obj_add_event_cb(face, draw_face, LV_EVENT_DRAW_MAIN, NULL);

    // 先画秒、分，时（白色大点）压在最上面
    s_sec = dot(p, D_SEC, C_SEC);
    s_min = dot(p, D_MIN, C_MIN);
    s_hour = dot(p, D_HOUR, C_HOUR);
    s_none = uk_label(p, &font_cn_24, C_RING, LV_ALIGN_CENTER, 0, 0);   // 没对过时显示「--」
    lv_label_set_text(s_none, "--");
    uk_show(s_none, false);
}

static void update(const ride_state_t *s)
{
    (void)s;
    struct tm t;
    bool ok = sys_clock(&t);
    uk_show(s_none, !ok);
    if (!ok) {   // 没对过时：三个点都不显示，圆心显示「--」
        uk_show(s_hour, false);
        uk_show(s_min, false);
        uk_show(s_sec, false);
        return;
    }
    dot_set(s_hour, R_HOUR, (t.tm_hour % 12 + t.tm_min / 60.0f) * 30);
    dot_set(s_min, R_MIN, (t.tm_min + t.tm_sec / 60.0f) * 6);
    dot_set(s_sec, R_SEC, t.tm_sec * 6);
}

const dial_t dial_car_dots = {"dots", create, update, NULL, NULL, DIAL_MAIN};
