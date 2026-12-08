// 汽车 · 黑色密刻度：0–240 km/h 密刻度（每 2 km/h 一格，每 20 一根长刻度和数字），红色长指针随车速，
// 上方大字车速、km/h，右侧档位红圈；下方两个小副表（左：电池，右：油量/电量）和胎压四格。
// 没有的数据：胎压显示「--」；档位没有数据时也是「--」。左副表是电瓶电压表（OBD has_batt_v，10–16 V 满量程），
// 右副表是油量/电量（has_fuel）；没有数据的那个副表不画指针。
// 刻度数字按量程写 0、20 … 240。
#include <math.h>
#include "uk.h"
#include "app.h"
static lv_obj_t *s_gear;

#define C_BG     0x000000
#define C_WHITE  0xFCFFFF
#define C_UNIT   0x6B6F73
#define C_RED    0xD6000F
#define C_GEAR   0xD72916

enum {
    TICK_R = 228, SCALE_START = 135, SCALE_SWEEP = 270, MAX_KMH = 240,
    LABEL_R = 178,
    NEEDLE_R = 228, NEEDLE_W = 5, HUB_R = 9,
    SUB_Y = 297, SUB_LX = 170, SUB_RX = 296, SUB_R = 32,
};

static lv_obj_t *s_speed, *s_needle, *s_fuel;
static int s_needle_a10 = SCALE_START * 10;     // 0.1°
static int s_fuel_a10 = -1;                     // -1 = 不画
static int s_volt_a10 = -1;                     // 左副表（电瓶电压）指针角度，-1 = 不画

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

static void line_polar(lv_layer_t *layer, lv_draw_line_dsc_t *d, int cx, int cy, float a_deg, float r0, float r1)
{
    float a = a_deg * 3.14159265f / 180.0f, c = cosf(a), s = sinf(a);
    d->p1.x = (lv_value_precise_t)lroundf(cx + r0 * c);
    d->p1.y = (lv_value_precise_t)lroundf(cy + r0 * s);
    d->p2.x = (lv_value_precise_t)lroundf(cx + r1 * c);
    d->p2.y = (lv_value_precise_t)lroundf(cy + r1 * s);
    lv_draw_line(layer, d);
}

static void tri(lv_layer_t *layer, uint32_t c, int x0, int y0, int x1, int y1, int x2, int y2)
{
    lv_draw_triangle_dsc_t t;
    lv_draw_triangle_dsc_init(&t);
    t.color = lv_color_hex(c);
    t.p[0] = (lv_point_precise_t){x0, y0};
    t.p[1] = (lv_point_precise_t){x1, y1};
    t.p[2] = (lv_point_precise_t){x2, y2};
    lv_draw_triangle(layer, &t);
}

// 两个副表：270° 细圆弧、11 根向内短刻度、中心小圆点；下面闪电和充电桩图标
static void subdials_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_arc_dsc_t a;
    lv_draw_arc_dsc_init(&a);
    a.color = lv_color_hex(C_WHITE);
    a.width = 2;
    a.radius = SUB_R;
    a.start_angle = SCALE_START;
    a.end_angle = SCALE_START + SCALE_SWEEP;
    a.rounded = 1;
    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    l.color = lv_color_hex(C_WHITE);
    l.width = 2;
    l.round_start = l.round_end = 1;
    const int xs[2] = {SUB_LX, SUB_RX};
    for (int k = 0; k < 2; k++) {
        a.center.x = xs[k];
        a.center.y = SUB_Y;
        lv_draw_arc(layer, &a);
        for (int i = 0; i <= 10; i++)
            line_polar(layer, &l, xs[k], SUB_Y, SCALE_START + 27.0f * i, SUB_R - 6, SUB_R - 1);
    }
    // 副表指针：右表按油量，左表按电瓶电压；没有数据的不画
    l.width = 3;
    if (s_fuel_a10 >= 0) line_polar(layer, &l, SUB_RX, SUB_Y, s_fuel_a10 / 10.0f, 0, SUB_R - 2);
    if (s_volt_a10 >= 0) line_polar(layer, &l, SUB_LX, SUB_Y, s_volt_a10 / 10.0f, 0, SUB_R - 2);
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = lv_color_hex(C_WHITE);
    r.radius = LV_RADIUS_CIRCLE;
    for (int k = 0; k < 2; k++) {
        lv_area_t d = {xs[k] - 3, SUB_Y - 3, xs[k] + 3, SUB_Y + 3};
        lv_draw_rect(layer, &r, &d);
    }

    // 闪电（左表下方）
    tri(layer, C_WHITE, 176, 330, 162, 344, 174, 344);
    tri(layer, C_WHITE, 166, 355, 179, 341, 166, 341);

    // 充电桩（右表下方）：外框、上窗、下半实心里挖一个闪电，右侧油枪软管和枪头
    r.radius = 2;
    r.bg_opa = LV_OPA_TRANSP;
    r.border_color = lv_color_hex(C_WHITE);
    r.border_width = 2;
    r.border_opa = LV_OPA_COVER;
    lv_area_t body = {292, 330, 305, 352};
    lv_draw_rect(layer, &r, &body);
    r.bg_opa = LV_OPA_COVER;
    r.border_width = 0;
    lv_area_t lower = {292, 340, 305, 352};
    lv_draw_rect(layer, &r, &lower);
    r.radius = 0;
    lv_area_t foot = {291, 351, 306, 352};      // 底座比机身宽 1 px
    lv_draw_rect(layer, &r, &foot);
    tri(layer, C_BG, 301, 341, 296, 347, 300, 347);
    tri(layer, C_BG, 297, 350, 302, 344, 298, 344);
    l.width = 2;
    static const lv_point_precise_t hose[] = {{305, 343}, {308, 343}, {308, 349}, {311, 349}, {311, 337}};
    for (int i = 0; i < 4; i++) {
        l.p1 = hose[i];
        l.p2 = hose[i + 1];
        lv_draw_line(layer, &l);
    }
    r.radius = LV_RADIUS_CIRCLE;
    lv_area_t nozzle = {309, 334, 313, 338};
    lv_draw_rect(layer, &r, &nozzle);
}

static void needle_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    l.color = lv_color_hex(C_RED);
    l.width = NEEDLE_W;
    line_polar(layer, &l, UK_C, UK_C, s_needle_a10 / 10.0f, 0, NEEDLE_R);
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = lv_color_hex(C_RED);
    r.radius = LV_RADIUS_CIRCLE;
    lv_area_t hub = {UK_C - HUB_R, UK_C - HUB_R, UK_C + HUB_R, UK_C + HUB_R};
    lv_draw_rect(layer, &r, &hub);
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
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    // 121 根刻度：每 2.25° 一根，长 10、宽 3；每 10 根一根长 20、宽 4
    uk_ticks(p, TICK_R, SCALE_START, SCALE_SWEEP, 120, 10, 10, 20, 3, 4, C_WHITE, C_WHITE, -1, 0);
    for (int i = 0; i <= 12; i++) {
        float a = (SCALE_START + SCALE_SWEEP * i / 12.0f) * 3.14159265f / 180.0f;
        char t[8];
        snprintf(t, sizeof t, "%d", i * 20);
        text_at(p, &font_lato_31, C_WHITE, UK_C + (int)lroundf(LABEL_R * cosf(a)),
                UK_C + (int)lroundf(LABEL_R * sinf(a)), t);
    }

    s_fuel = layer_obj(p, subdials_draw);

    static const char *const cap[] = {"胎压", "bar"};
    scaled(text_at(p, &font_cn_32, C_WHITE, 233, 398, cap[0]), 230);
    text_at(p, &font_cn_24, C_WHITE, 232, 430, cap[1]);
    static const struct { int x, y; } tire[4] = {{171, 393}, {295, 393}, {171, 429}, {295, 429}};
    for (int i = 0; i < 4; i++) scaled(text_at(p, &font_cn_32, C_WHITE, tire[i].x, tire[i].y, "--"), 230);

    s_speed = text_at(p, &font_mb_82, C_WHITE, 237, 143, "--");   // x 237：120 的墨迹中心在 235.5
    text_at(p, &font_cn_24, C_UNIT, 234, 199, "km/h");

    uk_dot(p, 31, C_GEAR, LV_ALIGN_CENTER, 333 - UK_C, 195 - UK_C);
    s_gear = text_at(p, &font_mb_44, C_WHITE, 333, 195, "--");   // 档位

    s_needle = layer_obj(p, needle_draw);
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    bool ok = uk_speed_ok(s);
    int v = uk_speed(s);
    uk_text(s_speed, ok ? "%d" : "--", v);
    int a10 = SCALE_START * 10 + LV_CLAMP(0, ok ? v : 0, MAX_KMH) * SCALE_SWEEP * 10 / MAX_KMH;
    if (a10 != s_needle_a10) {
        s_needle_a10 = a10;
        lv_obj_invalidate(s_needle);
    }
    int f10 = s->obd_connected && s->has_fuel
            ? SCALE_START * 10 + LV_CLAMP(0, s->fuel_pct, 100) * SCALE_SWEEP / 10 : -1;
    // 电瓶电压 10–16 V 对 0–270°（14 V 左右的充电电压指在 2/3 处）
    int b10 = s->obd_connected && s->has_batt_v
            ? SCALE_START * 10 + (int)lroundf(LV_CLAMP(0.0f, (s->batt_v - 10.0f) / 6.0f, 1.0f) * SCALE_SWEEP * 10) : -1;
    if (f10 != s_fuel_a10 || b10 != s_volt_a10) {
        s_fuel_a10 = f10;
        s_volt_a10 = b10;
        lv_obj_invalidate(s_fuel);
    }
}

const dial_t dial_car_dense = {"dense", create, update, NULL, NULL, DIAL_MAIN};
