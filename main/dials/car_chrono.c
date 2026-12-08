// 汽车 · 运动计时风指针时钟：60 格秒表刻度、中间车速框（车速 KM/H · 档位）、底部实时/电压胶囊
#include <math.h>
#include "uk.h"
#include "app.h"
#include "sys.h"
static lv_obj_t *s_gear;

#define C_BG      0x030303
#define C_WHITE   0xF4F4FA
#define C_RED     0xF4343A
#define C_TAIL    0xF66A3C
#define C_NAVY    0x221E52
#define C_TRACK   0x0F0D2E
#define C_MINOR   0x5E5C88
#define C_LILAC   0xD3CCF4
#define C_ARC_RED 0xF02A4C
#define C_SPORT   0xBDB6DA
#define C_GREEN   0x62FF94
#define C_CAP_RIM 0x9A98AC

enum {
    CX = 235, CY = 232,      // 刻度和数字的圆心；指针轴在 (234,234)
    PX = 234, PY = 234,
    // 60 格：每格细刻度，逢 5 一根外粗划和一根内粗划
    MINOR_IN = 195, MINOR_OUT = 201, MINOR_W = 2,
    MAJOR_IN = 189, MAJOR_OUT = 201, MAJOR_W = 4,
    INNER_IN = 121, INNER_OUT = 133,
    LABEL_R = 166,
    HOUR_LEN = 98, HOUR_TAIL = 17, HOUR_W = 9,
    MIN_LEN = 147, MIN_W = 8, MIN_TIP_W = 3,
    SEC_LEN = 186, SEC_W = 4, SEC_TAIL = 40, SEC_TAIL_W = 8,
    CAP_R = 7, CAP_IN_R = 2,
};

static lv_obj_t *s_face, *s_speed, *s_volt, *s_live, *s_batt;
static int s_h = -1, s_m = -1, s_s = -1;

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

// deg：0° 在 12 点，顺时针；从半径 r0 画到 r1（r0 可为负，表示尾巴）
static void radial(lv_layer_t *layer, float cx, float cy, float deg, float r0, float r1,
                   int w, uint32_t c, bool round)
{
    float a = (deg - 90) * 3.14159265f / 180.0f;
    float dx = cosf(a), dy = sinf(a);
    line(layer, cx + r0 * dx, cy + r0 * dy, cx + r1 * dx, cy + r1 * dy, w, c, round);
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

static void ticks_draw(lv_event_t *e)
{
    lv_area_t b;
    lv_obj_get_coords(lv_event_get_target(e), &b);
    lv_layer_t *layer = lv_event_get_layer(e);
    float cx = b.x1 + CX, cy = b.y1 + CY;

    for (int i = 0; i < 60; i++) {
        float deg = i * 6;
        if (i % 5) {
            radial(layer, cx, cy, deg, MINOR_IN, MINOR_OUT, MINOR_W, C_MINOR, false);
            continue;
        }
        // 30 的外划露在底部胶囊下面，只画一道细灰线
        if (i == 30) radial(layer, cx, cy, deg, MAJOR_IN, MAJOR_OUT, MINOR_W, C_MINOR, false);
        else radial(layer, cx, cy, deg, MAJOR_IN, MAJOR_OUT, MAJOR_W, i ? C_WHITE : C_RED, false);
        // 12 点的内划照画（顶部没有标题胶囊，D16）
        radial(layer, cx, cy, deg, INNER_IN, INNER_OUT, MAJOR_W, C_WHITE, false);
    }
}

static void hands_draw(lv_event_t *e)
{
    if (s_h < 0) return;
    lv_area_t b;
    lv_obj_get_coords(lv_event_get_target(e), &b);
    lv_layer_t *layer = lv_event_get_layer(e);
    float cx = b.x1 + PX, cy = b.y1 + PY;
    float hd = (s_h % 12) * 30 + s_m * 0.5f, md = s_m * 6 + s_s * 0.1f, sd = s_s * 6;
    radial(layer, cx, cy, hd, -HOUR_TAIL, HOUR_LEN, HOUR_W, C_WHITE, false);
    // 分针由粗到细：根部一段宽、尖部一段窄
    radial(layer, cx, cy, md, 0, MIN_LEN * 0.85f, MIN_W, C_WHITE, false);
    radial(layer, cx, cy, md, MIN_LEN * 0.85f - 1, MIN_LEN, MIN_TIP_W, C_WHITE, true);
    radial(layer, cx, cy, sd, -SEC_TAIL, -8, SEC_TAIL_W, C_TAIL, true);
    radial(layer, cx, cy, sd, -8, SEC_LEN, SEC_W, C_RED, true);
    disc(layer, cx, cy, CAP_R + 1, C_CAP_RIM);
    disc(layer, cx, cy, CAP_R, C_WHITE);
    disc(layer, cx, cy, CAP_IN_R, C_RED);
}

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, t);
    return l;
}

static lv_obj_t *layer_obj(lv_obj_t *p, lv_event_cb_t cb)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, UK_W, UK_W);
    lv_obj_center(o);
    lv_obj_add_event_cb(o, cb, LV_EVENT_DRAW_MAIN, NULL);
    return o;
}

static lv_obj_t *outline(lv_obj_t *p, int x1, int y1, int x2, int y2, int radius)
{
    lv_obj_t *o = uk_box(p, x2 - x1, y2 - y1, radius, C_BG, C_NAVY, LV_ALIGN_TOP_LEFT, x1, y1);
    lv_obj_set_style_border_width(o, 2, 0);
    return o;
}

static lv_obj_t *row(lv_obj_t *p, int x, int y, int gap)
{
    lv_obj_t *r = lv_obj_create(p);
    lv_obj_remove_style_all(r);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(r, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, gap, 0);
    lv_obj_align(r, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    return r;
}

static void scale(lv_obj_t *o, int s)   // 等比，只许 231..281（90%–110%）
{
    lv_obj_set_style_transform_pivot_x(o, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(o, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(o, LV_CLAMP(231, s, 281), 0);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_CENTER, 0, 0);

    // 外圈两条很暗的细轨道线，细刻度夹在中间
    for (int i = 0; i < 2; i++) {
        lv_obj_t *a = uk_arc(p, i ? 211 : 202, 2, 0, 360, C_TRACK, C_TRACK);
        lv_obj_align(a, LV_ALIGN_CENTER, CX - UK_C, CY - UK_C);
    }
    // 右上一段淡紫弧、右下一段红弧（装饰，固定不动）
    lv_obj_t *a = uk_arc(p, 216, 4, 324, 15, C_LILAC, C_LILAC);
    lv_obj_align(a, LV_ALIGN_CENTER, PX - UK_C, PY - UK_C);
    a = uk_arc(p, 210, 4, 23, 17, C_ARC_RED, C_ARC_RED);
    lv_obj_align(a, LV_ALIGN_CENTER, PX - UK_C, PY - UK_C);

    // 刻度在胶囊和框下面：底部胶囊盖住 25、30、35 的外划
    layer_obj(p, ticks_draw);

    // dx/dy：各数字逐个微调位置
    static const struct { int k; const char *t; int dx, dy; } labels[] = {
        {0, "60", 2, 0}, {2, "10", 5, 1}, {3, "15", 2, 4}, {4, "20", -2, 4}, {5, "25", -5, 1},
        {7, "35", -2, -4}, {8, "40", 0, -3}, {9, "45", 1, -1}, {10, "50", 2, -2},
    };
    for (unsigned i = 0; i < sizeof labels / sizeof labels[0]; i++) {
        float r = (labels[i].k * 30 - 90) * 3.14159265f / 180.0f;
        // 字高 11 px，等比放大 104% 到约 12 px，再大就太宽
        scale(text_at(p, &font_mxb_16, labels[i].k ? C_WHITE : C_RED, CX + labels[i].dx + (int)lroundf(LABEL_R * cosf(r)),
                      CY + 1 + labels[i].dy + (int)lroundf(LABEL_R * sinf(r)), labels[i].t), 266);
    }

    // 顶部不画标题胶囊（D16 O2）
    lv_obj_t *sport = text_at(p, &font_cnb_10, C_SPORT, 235, 155, "SPORT · CHRONO");
    lv_obj_set_style_text_letter_space(sport, 3, 0);

    // 中间车速框：车速 KM/H · 档位（没有档位数据时显示 --）
    outline(p, 167, 291, 296, 320, 5);
    lv_obj_t *r = row(p, 232, 306, 6);
    s_speed = uk_label(r, &font_mxb_16, C_WHITE, LV_ALIGN_DEFAULT, 0, 0);
    lv_label_set_text(s_speed, "--");
    lv_label_set_text(uk_label(r, &font_mxb_16, C_WHITE, LV_ALIGN_DEFAULT, 0, 0), "KM/H");
    uk_dot(r, 2, C_WHITE, LV_ALIGN_DEFAULT, 0, 0);
    s_gear = uk_label(r, &font_mxb_16, C_WHITE, LV_ALIGN_DEFAULT, 0, 0);
    lv_label_set_text(s_gear, "--");

    // 底部胶囊：绿点「实时」| 绿电池 电压
    outline(p, 130, 384, 327, 419, 17);
    s_live = uk_dot(p, 3, C_GREEN, LV_ALIGN_CENTER, 145 - UK_C, 401 - UK_C);
    text_at(p, &font_cnb_16, C_WHITE, 188, 401, "实时");
    uk_box(p, 1, 18, 0, C_NAVY, 0, LV_ALIGN_TOP_LEFT, 221, 393);
    // 汽车蓄电池（公共画法）：顶上两根极柱，电量按电瓶电压
    s_batt = uk_batt(p, UK_BATT_LINE | UK_BATT_POSTS, 16, 12, C_GREEN, UK_BATT_NO_DIM);
    lv_obj_align(s_batt, LV_ALIGN_TOP_LEFT, 229, 396);
    s_volt = text_at(p, &font_mxb_20, C_WHITE, 274, 402, "--");
    scale(s_volt, 264);

    // 指针在最上层（时针压住车速框的字）
    s_face = layer_obj(p, hands_draw);
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    // 电压按 has_batt_v：车不回电压时「--」、电池空壳
    bool has_bv = s->obd_connected && s->has_batt_v;
    uk_batt_set(s_batt, uk_batt_pct_12v(has_bv, s->batt_v));
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
    if (has_bv) uk_text(s_volt, "%.1fV", s->batt_v);
    else uk_text(s_volt, "--");
    uk_bg(s_live, s->obd_connected ? C_GREEN : C_MINOR);

    struct tm now = {0};
    int h = -1, m = -1, sec = -1;
    if (sys_clock(&now)) {
        h = now.tm_hour;
        m = now.tm_min;
        sec = now.tm_sec;
    }
    if (h == s_h && m == s_m && sec == s_s) return;
    s_h = h;
    s_m = m;
    s_s = sec;
    lv_obj_invalidate(s_face);
}

const dial_t dial_car_chrono = {"chrono", create, update, NULL, NULL, DIAL_MAIN};
