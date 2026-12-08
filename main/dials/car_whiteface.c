// 汽车 · 白色表面黄红区：黑色表圈带缺口刻度 0–8（×1000 转），6–7 黄区、7–8 红区（表圈色带 + 盘面渐变扇形），
// 红色短指针随转速，中间档位红圈、大字车速、km/h，底部黑色胎压面板。
// 没有的数据：胎压显示「--」；档位没有数据时也是「--」。品牌字样不做。
#include <math.h>
#include "uk.h"
#include "app.h"
static lv_obj_t *s_gear;
// 本表盘专用：Noto Sans CJK SC Medium 39，0-8（比共用的思源 Normal 粗一档，用户要「再粗一点点」）
LV_FONT_DECLARE(font_whiteface_39);

#define C_FACE    0xFDFBFC
#define C_BLACK   0x000000
#define C_LINE    0xFFFFFF
#define C_TEXT    0x000000
#define C_UNIT    0x30343A
#define C_YELLOW  0xECB035
#define C_RED     0xDC2119
#define C_NEEDLE  0xD6000F
#define C_GEAR    0xD5321E

enum {
    FACE_R = 206,
    OUT_R = 232, OUT_W = 3, OUT_START = 131, OUT_SWEEP = 278,  // 白色外框线，底部 49°–131° 没有
    NOTCH_IN = 213, NOTCH_HALF = 5,                           // 缺口：内端半径、半宽（px）
    BAND_IN = 214, BAND_OUT = 229,                            // 表圈黄/红色带
    NEEDLE_IN = 145, NEEDLE_OUT = 221, NEEDLE_W = 6,
    MAX_RPM = 8000,
};
#define SCALE_A0   141.3f      // 0 的角度
#define SCALE_STEP 32.14f      // 每 1000 转

static lv_obj_t *s_needle_obj, *s_speed;
static float s_needle_a = SCALE_A0;

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, t);
    return l;
}

// 等比缩放，只许 90%–110%（230–282）
static lv_obj_t *scaled(lv_obj_t *o, int k)
{
    lv_obj_set_style_transform_pivot_x(o, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(o, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(o, LV_CLAMP(230, k, 282), 0);
    return o;
}

static lv_point_precise_t polar(float a_deg, float r)
{
    float a = a_deg * 3.14159265f / 180.0f;
    lv_point_precise_t p = {(lv_value_precise_t)lroundf(UK_C + r * cosf(a)),
                            (lv_value_precise_t)lroundf(UK_C + r * sinf(a))};
    return p;
}

// 沿 a_deg 方向、偏离半径线 off px 的一条线段（缺口两边是平行线）
static void radial_line(lv_layer_t *layer, lv_draw_line_dsc_t *d, float a_deg, float off, float r0, float r1)
{
    float a = a_deg * 3.14159265f / 180.0f, c = cosf(a), s = sinf(a);
    d->p1.x = (lv_value_precise_t)lroundf(UK_C + r0 * c - off * s);
    d->p1.y = (lv_value_precise_t)lroundf(UK_C + r0 * s + off * c);
    d->p2.x = (lv_value_precise_t)lroundf(UK_C + r1 * c - off * s);
    d->p2.y = (lv_value_precise_t)lroundf(UK_C + r1 * s + off * c);
    lv_draw_line(layer, d);
}

static uint32_t lerp(uint32_t a, uint32_t b, int t, int n)   // t/n：0 → a，n → b
{
    lv_color_t c = lv_color_mix(lv_color_hex(b), lv_color_hex(a), (uint8_t)(t * 255 / n));
    return lv_color_to_u32(c) & 0xFFFFFF;
}

// 盘面：中间一块淡灰蓝，r≈150 处过渡到白；6–7、7–8 两个渐变扇形（外沿浓、往里淡成白）
static void face_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = UK_C;
    d.center.y = UK_C;

    // 中心淡灰：r 0..60 #E8ECF1，100 #EFF4F6，125 #F3F3F5，140 #F8F6F7，150 白
    static const struct { int r; uint32_t c; } grey[] = {
        {60, 0xE8ECF1}, {100, 0xEFF4F6}, {125, 0xF3F3F5}, {140, 0xF8F6F7}, {152, C_FACE},
    };
    d.start_angle = 0;
    d.end_angle = 360;
    for (int r = 150; r > 60; r -= 3) {
        int k = 0;
        while (grey[k + 1].r < r) k++;
        d.radius = r + 2;
        d.width = 4;
        d.color = lv_color_hex(lerp(grey[k].c, grey[k + 1].c, r - grey[k].r, grey[k + 1].r - grey[k].r));
        lv_draw_arc(layer, &d);
    }
    d.radius = 61;
    d.width = 61;
    d.color = lv_color_hex(grey[0].c);
    lv_draw_arc(layer, &d);

    // 扇形：径向颜色表（半径 → 颜色），r 140 以内是白
    static const struct { int r; uint32_t y, red; } wedge[] = {
        {140, 0xFBFAF4, 0xF1E4E2}, {145, 0xF9F8E8, 0xEDD9D4}, {155, 0xF9F0C5, 0xF1BBB3},
        {165, 0xF7E794, 0xEB9C8C}, {175, 0xF2D86B, 0xE57C6B}, {185, 0xF0CA46, 0xDF614C},
        {195, 0xEDBB28, 0xDC4530}, {FACE_R, 0xEEB022, 0xD8301D},
    };
    for (int r = 141; r <= FACE_R; r += 2) {
        int k = 0;
        while (wedge[k + 1].r < r) k++;
        int t = r - wedge[k].r, n = wedge[k + 1].r - wedge[k].r;
        d.radius = r + 1;
        d.width = 3;
        d.start_angle = 335;
        d.end_angle = 366;
        d.color = lv_color_hex(lerp(wedge[k].y, wedge[k + 1].y, t, n));
        lv_draw_arc(layer, &d);
        d.start_angle = 369;
        d.end_angle = 397;
        d.color = lv_color_hex(lerp(wedge[k].red, wedge[k + 1].red, t, n));
        lv_draw_arc(layer, &d);
    }
}

// 表圈：黄区细刻线、白外框线、17 个缺口（每 0.5 一个）
static void bezel_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    // 黄区每半格 4 根黑细线
    l.color = lv_color_hex(C_BLACK);
    l.width = 2;
    for (int i = 0; i < 10; i++) {
        if (i % 5 == 0) continue;
        radial_line(layer, &l, SCALE_A0 + SCALE_STEP * (6 + i * 0.1f), 0, BAND_IN, BAND_OUT);
    }
    for (int k = 0; k <= 16; k++) {
        float a = SCALE_A0 + SCALE_STEP * 0.5f * k;
        // 缺口里是黑的（盖住外框线和色带），三边白线
        l.color = lv_color_hex(C_BLACK);
        l.width = 2 * NOTCH_HALF - 1;
        radial_line(layer, &l, a, 0, NOTCH_IN, UK_C + 1);
        l.color = lv_color_hex(C_LINE);
        l.width = 2;
        radial_line(layer, &l, a, -NOTCH_HALF, NOTCH_IN - 1, OUT_R - 1);
        radial_line(layer, &l, a, NOTCH_HALF, NOTCH_IN - 1, OUT_R - 1);
        float a_r = a * 3.14159265f / 180.0f, c = cosf(a_r), s = sinf(a_r);
        l.p1.x = (lv_value_precise_t)lroundf(UK_C + NOTCH_IN * c + NOTCH_HALF * s);
        l.p1.y = (lv_value_precise_t)lroundf(UK_C + NOTCH_IN * s - NOTCH_HALF * c);
        l.p2.x = (lv_value_precise_t)lroundf(UK_C + NOTCH_IN * c - NOTCH_HALF * s);
        l.p2.y = (lv_value_precise_t)lroundf(UK_C + NOTCH_IN * s + NOTCH_HALF * c);
        lv_draw_line(layer, &l);
    }
}

// 底部胎压面板：顶边 y=361 两角小圆角，两侧 45° 斜向外下
static void panel_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = lv_color_hex(C_BLACK);
    r.radius = 6;
    lv_area_t a = {118, 361, UK_W - 1 - 118, UK_W + 20};
    lv_draw_rect(layer, &r, &a);
    lv_draw_triangle_dsc_t t;
    lv_draw_triangle_dsc_init(&t);
    t.color = lv_color_hex(C_BLACK);
    // 两条 45° 斜边，从顶边两端 (121,361)、(345,361) 斜向外下
    t.p[0] = (lv_point_precise_t){121, 361};
    t.p[1] = (lv_point_precise_t){121, UK_W};
    t.p[2] = (lv_point_precise_t){16, UK_W};
    lv_draw_triangle(layer, &t);
    t.p[0] = (lv_point_precise_t){UK_W - 1 - 121, 361};
    t.p[1] = (lv_point_precise_t){UK_W - 1 - 121, UK_W};
    t.p[2] = (lv_point_precise_t){UK_W - 1 - 16, UK_W};
    lv_draw_triangle(layer, &t);
}

static void needle_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    l.color = lv_color_hex(C_NEEDLE);
    l.width = NEEDLE_W;
    l.p1 = polar(s_needle_a, NEEDLE_IN);
    l.p2 = polar(s_needle_a, NEEDLE_OUT);
    lv_draw_line(layer, &l);
}

static lv_obj_t *layer_obj(lv_obj_t *p, lv_event_cb_t cb)
{
    lv_obj_t *o = uk_box(p, UK_W, UK_W, 0, 0, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(o, cb, LV_EVENT_DRAW_MAIN, NULL);
    return o;
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BLACK, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    uk_box(p, 2 * FACE_R, 2 * FACE_R, LV_RADIUS_CIRCLE, C_FACE, 0, LV_ALIGN_CENTER, 0, 0);
    layer_obj(p, face_draw);

    // 表圈色带：6–7 黄、7–8 红（缺口和细刻线在 bezel_draw 里压上去）
    lv_obj_t *y = uk_arc(p, BAND_OUT, BAND_OUT - BAND_IN, 335, 31, C_YELLOW, C_YELLOW);
    lv_obj_set_style_arc_rounded(y, false, LV_PART_MAIN);
    lv_obj_t *r = uk_arc(p, BAND_OUT + 1, BAND_OUT - BAND_IN + 1, 7, 32, C_RED, C_RED);
    lv_obj_set_style_arc_rounded(r, false, LV_PART_MAIN);
    lv_obj_t *out = uk_arc(p, OUT_R, OUT_W, OUT_START, OUT_SWEEP, C_LINE, C_LINE);
    lv_obj_set_style_arc_rounded(out, false, LV_PART_MAIN);
    layer_obj(p, bezel_draw);

    // 刻度数字（字心位置，各字离圆心 170–189 不等）
    static const struct { int x, y; } pos[9] = {
        {90, 356}, {53, 255}, {77, 161}, {136, 81}, {232, 63}, {329, 82}, {396, 162}, {409, 255}, {375, 352},
    };
    for (int i = 0; i <= 8; i++) {
        char t[2] = {(char)('0' + i), 0};
        text_at(p, &font_whiteface_39, C_TEXT, pos[i].x, pos[i].y, t);
    }

    layer_obj(p, panel_draw);
    static const char *const cap[] = {"胎压", "bar"};
    scaled(text_at(p, &font_cn_32, C_LINE, 233, 400, cap[0]), 230);
    text_at(p, &font_cn_24, C_LINE, 232, 432, cap[1]);
    static const struct { int x, y; } tire[4] = {{171, 395}, {295, 395}, {171, 431}, {295, 431}};
    for (int i = 0; i < 4; i++) scaled(text_at(p, &font_cn_32, C_LINE, tire[i].x, tire[i].y, "--"), 230);

    // 档位红圈
    uk_dot(p, 31, C_GEAR, LV_ALIGN_CENTER, 133 - UK_C, 235 - UK_C);
    s_gear = text_at(p, &font_mb_44, C_LINE, 133, 235, "--");

    s_speed = text_at(p, &font_nsb_79, C_TEXT, 233, 235, "--");
    text_at(p, &font_cn_24, C_UNIT, 229, 283, "km/h");

    s_needle_obj = layer_obj(p, needle_draw);
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    bool ok = uk_speed_ok(s);
    int v = uk_speed(s);
    uk_text(s_speed, ok ? "%d" : "--", v);
    // 车不支持转速（has_rpm 为假）时指针停在 0
    int rpm = s->obd_connected && s->has_rpm ? LV_CLAMP(0, s->rpm, MAX_RPM) : 0;
    float a = SCALE_A0 + SCALE_STEP * rpm / 1000.0f;
    if (fabsf(a - s_needle_a) > 0.05f) {
        s_needle_a = a;
        lv_obj_invalidate(s_needle_obj);
    }
}

const dial_t dial_car_whiteface = {"whiteface", create, update, NULL, NULL, DIAL_MAIN};
