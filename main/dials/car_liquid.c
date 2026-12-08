// 汽车 · 液面：橙色液面，液面高度 = 油量。原来的蓝色液面配色已删。
#include <math.h>
#include "uk.h"
#include "app.h"
#include "sys.h"
static lv_obj_t *s_gear;

#define RING_R 201
#define RING_W 19
#define RING_PINK 0xBF8B92
#define RING_LOWER 0x9C646A
#define WATER_BLUE 0x78B4FC
#define BLUE_MID 0xB8B8FA
#define STEAM_WHITE 0xF4F2FF
#define TEMP_START 119
#define TEMP_SWEEP 85
#define TEMP_W 24
#define TEMP_STEPS 60
#define UNIT_PINK 0xE06AA6
#define UNIT_X -5
#define UNIT_Y 57
#define PCT_PINK 0xD9619F
#define CLOCK_ORANGE 0xFA9722
#define CLOCK_COLON_X 232
#define CLOCK_Y 84
#define CLOCK_DOT_Y 90
#define CLOCK_SCALE 232
#define PCT_LOW 0xF0507E
#define BAR_X 108
#define BAR_LEFT_W 114
#define BAR_RIGHT_X 246
#define BAR_RIGHT_W 114
#define BAR_MARK_W 6
#define RPM_SPLIT 2500
#define RPM_MAX 7000
#define FUEL_LOW_Y 434
#define FUEL_HIGH_Y 225
#define FUEL_EDGE_H 16
#define FUEL_BLEND_H 20
#define FUEL_EDGE 0xBA3808
#define FUEL_ORANGE 0xFF9410

typedef struct {
    uint32_t bg, bowl, edge, body, body_bottom;
    int temp_r, temp_w;                   // 水温弧外半径、宽
    uint32_t clock;
    int clock_y, clock_dot_y;
    uint32_t bar;
    const lv_font_t *speed_font;
    int speed_scale, speed_y;
    uint32_t speed, unit, gear, pct, pct_low;
    int unit_y, gear_y, pct_y;
    const lv_font_t *pct_font;
} pal_t;

static const pal_t PAL[1] = {
    {0x101315, 0x131719, FUEL_EDGE, FUEL_ORANGE, 0xFFAD2B, RING_R, TEMP_W,
     CLOCK_ORANGE, CLOCK_Y, CLOCK_DOT_Y, 0x856F7A, &font_sw_110, 232, -15,
     0xFFF5F2, UNIT_PINK, 0xFFF5F2, PCT_PINK, PCT_LOW, UNIT_Y, 114, 178, &font_cnb_24},
};

static lv_obj_t *s_liquid, *s_fuel_body;
static lv_obj_t *s_speed, *s_pct, *s_temp_arc, *s_bar_mark;
static lv_obj_t *s_hour, *s_min, *s_colon[2], *s_clock_none;
static int s_temp_pm;

static lv_obj_t *flat_arc(lv_obj_t *p, int width, int start, int sweep, uint32_t track, uint32_t fill)
{
    lv_obj_t *arc = uk_arc(p, RING_R, width, start, sweep, track, fill);
    lv_obj_set_style_arc_rounded(arc, false, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(arc, false, LV_PART_INDICATOR);
    lv_obj_set_y(arc, -2);
    return arc;
}

static void set_label_scale(lv_obj_t *label, int scale)
{
    lv_obj_set_style_transform_pivot_x(label, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(label, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(label, scale, 0);
}

static void liquid_edges_draw(lv_event_t *e)
{
    // 液面两侧比中央高约 16 px。每行画出中央低凹之外的液面。
    static const uint8_t edge_x[FUEL_EDGE_H] = {
        181, 176, 171, 165, 157, 150, 143, 134, 125, 114, 101, 90, 70, 49, 31, 15
    };
    lv_area_t bounds;
    lv_obj_get_coords(lv_event_get_target(e), &bounds);
    lv_draw_rect_dsc_t rect;
    lv_draw_rect_dsc_init(&rect);
    rect.bg_color = lv_color_hex(PAL[0].edge);
    lv_layer_t *layer = lv_event_get_layer(e);
    for (int i = 0; i < FUEL_EDGE_H; i++) {
        int y = bounds.y1 + i;
        lv_area_t left = {bounds.x1, y, bounds.x1 + RING_R - edge_x[i], y};
        lv_area_t right = {bounds.x1 + RING_R + edge_x[i], y, bounds.x2, y};
        lv_draw_rect(layer, &rect, &left);
        lv_draw_rect(layer, &rect, &right);
    }
}

// 平涂、不做管状明暗，颜色只看高度：上面是蒸汽的白，往下越来越冷（水的蓝）。
// 色标按水温弧逐段取色（画布 y：389 蓝、330、285、255 淡紫白），量程顶端（y≈150）是蒸汽白。
static lv_color_t steam_color(int y)
{
    static const struct { int16_t y; uint32_t rgb; } stops[] = {
        {150, STEAM_WHITE}, {255, 0xC6BEEE}, {285, 0xA4ACF3}, {330, 0x92AEF6}, {392, WATER_BLUE},
    };
    if (y <= stops[0].y) return lv_color_hex(stops[0].rgb);
    for (int k = 0; k < 4; k++)
        if (y <= stops[k + 1].y)
            return lv_color_mix(lv_color_hex(stops[k + 1].rgb), lv_color_hex(stops[k].rgb),
                                (y - stops[k].y) * 255 / (stops[k + 1].y - stops[k].y));
    return lv_color_hex(stops[4].rgb);
}

static void temp_arc_draw(lv_event_t *e)
{
    const pal_t *P = &PAL[0];
    int end = TEMP_START + TEMP_SWEEP * s_temp_pm / 1000;
    if (end <= TEMP_START) return;
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = a.x1 + RING_R;
    d.center.y = a.y1 + RING_R;
    d.radius = P->temp_r;
    d.width = P->temp_w;
    lv_layer_t *layer = lv_event_get_layer(e);
    // 没走到的部分露出底下的粉环。已走过的部分分小段着色，颜色按段在全量程上的位置取，
    // 相邻段多画 1° 免得抗锯齿露缝。
    for (int i = 0; i < TEMP_STEPS; i++) {
        int a0 = TEMP_START + TEMP_SWEEP * i / TEMP_STEPS;
        if (a0 >= end) break;
        d.start_angle = a0;
        d.end_angle = LV_MIN(end, TEMP_START + TEMP_SWEEP * (i + 1) / TEMP_STEPS + 1);
        // 这一小段中点的画布高度（弧心在屏心上方 2 px）
        float mid = (a0 + d.end_angle) * 0.5f * 3.14159265f / 180.0f;
        d.color = steam_color(UK_C - 2 + (int)(sinf(mid) * (P->temp_r - P->temp_w / 2)));
        lv_draw_arc(layer, &d);
    }
}

static void set_gradient(lv_obj_t *obj, uint32_t bottom)
{
    lv_obj_set_style_bg_grad_color(obj, lv_color_hex(bottom), 0);
    lv_obj_set_style_bg_grad_dir(obj, LV_GRAD_DIR_VER, 0);
}

static void create(lv_obj_t *p)
{
    const pal_t *P = &PAL[0];
    uk_bg(p, P->bg);
    lv_obj_t *bowl = uk_box(p, 2 * RING_R, 2 * RING_R, LV_RADIUS_CIRCLE,
                           P->bowl, 0, LV_ALIGN_CENTER, 0, -2);
    lv_obj_set_style_clip_corner(bowl, true, 0);
    s_liquid = uk_box(bowl, 2 * RING_R, 2 * RING_R, 0, 0, 0,
                      LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_opa(s_liquid, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(s_liquid, liquid_edges_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_t *surface = uk_box(s_liquid, 2 * RING_R, FUEL_BLEND_H, 0, P->edge, 0,
                               LV_ALIGN_TOP_LEFT, 0, FUEL_EDGE_H);
    set_gradient(surface, P->body);
    s_fuel_body = uk_box(s_liquid, 2 * RING_R, 1, 0, P->body, 0,
                         LV_ALIGN_TOP_LEFT, 0, FUEL_EDGE_H + FUEL_BLEND_H);
    set_gradient(s_fuel_body, P->body_bottom);

    flat_arc(p, RING_W, TEMP_START, 245, RING_PINK, RING_PINK);
    flat_arc(p, RING_W, 4, 13, 0xAC757E, 0xAC757E);
    flat_arc(p, RING_W, 17, 43, RING_LOWER, RING_LOWER);
    s_temp_pm = 0;
    s_temp_arc = uk_box(p, 2 * RING_R, 2 * RING_R, 0, 0, 0, LV_ALIGN_CENTER, 0, -2);
    lv_obj_set_style_bg_opa(s_temp_arc, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(s_temp_arc, temp_arc_draw, LV_EVENT_DRAW_MAIN, NULL);

    // 时钟：font_rcb_30，只有数字，冒号用两个小方点。没对过时显示「--:--」。
    s_hour = uk_label(p, &font_rcb_30, P->clock, LV_ALIGN_TOP_RIGHT, -(UK_C * 2 - CLOCK_COLON_X), P->clock_y);
    s_min = uk_label(p, &font_rcb_30, P->clock, LV_ALIGN_TOP_LEFT, CLOCK_COLON_X + 3, P->clock_y);
    set_label_scale(s_hour, CLOCK_SCALE);
    set_label_scale(s_min, CLOCK_SCALE);
    for (int i = 0; i < 2; i++)
        s_colon[i] = uk_box(p, 3, 3, 0, P->clock, 0, LV_ALIGN_TOP_LEFT, CLOCK_COLON_X, P->clock_dot_y + 10 * i);
    s_clock_none = uk_label(p, &font_cnb_24, P->clock, LV_ALIGN_CENTER, 0, P->clock_y - 223);
    uk_text(s_clock_none, "--:--");
    uk_box(p, BAR_LEFT_W, 11, 5, P->bar, 0, LV_ALIGN_TOP_LEFT, BAR_X, 118);
    uk_box(p, BAR_RIGHT_W, 11, 5, P->bar, 0, LV_ALIGN_TOP_LEFT, BAR_RIGHT_X, 118);
    s_bar_mark = uk_box(p, BAR_MARK_W, 14, 3, 0x65FA50, 0, LV_ALIGN_TOP_LEFT, BAR_X, 116);

    s_speed = uk_label(p, P->speed_font, P->speed, LV_ALIGN_CENTER, 0, P->speed_y);
    set_label_scale(s_speed, P->speed_scale);
    // font_sw_20 缩到 90% 后笔画只剩 1 px。在右、下各叠一份半透明副本，笔画约 1.5–2 px，
    // 粗细合适，又不会糊成一团。
    static const struct { int8_t dx, dy; uint8_t opa; } unit_layers[] = {
        {1, 0, 150}, {0, 1, 150}, {0, 0, 255},
    };
    for (size_t i = 0; i < sizeof unit_layers / sizeof unit_layers[0]; i++) {
        lv_obj_t *unit = uk_label(p, &font_sw_20, P->unit, LV_ALIGN_CENTER,
                                  UNIT_X + unit_layers[i].dx, P->unit_y + unit_layers[i].dy);
        set_label_scale(unit, 231);
        lv_obj_set_style_text_opa(unit, unit_layers[i].opa, 0);
        uk_text(unit, "km/h");
    }
    s_gear = uk_label(p, &font_mb_56, P->gear, LV_ALIGN_CENTER, 0, P->gear_y);   // 水平居中
    uk_text(s_gear, "--");
    s_pct = uk_label(p, P->pct_font, P->pct, LV_ALIGN_CENTER, -3, P->pct_y);
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    const pal_t *P = &PAL[0];
    bool obd = s->obd_connected;
    struct tm now = {0};
    bool has_clock = sys_clock(&now);
    uk_show(s_hour, has_clock);
    uk_text(s_hour, "%02d", now.tm_hour);
    uk_text(s_min, "%02d", now.tm_min);
    uk_show(s_min, has_clock);
    uk_show(s_colon[0], has_clock);
    uk_show(s_colon[1], has_clock);
    uk_show(s_clock_none, !has_clock);
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
    bool has_fuel = obd && s->has_fuel;
    int pct = LV_CLAMP(0, s->fuel_pct, 100);
    uk_show(s_liquid, has_fuel && pct > 0);
    int y = FUEL_LOW_Y - pct * (FUEL_LOW_Y - FUEL_HIGH_Y) / 100;
    lv_obj_set_y(s_liquid, y - (UK_C - 2 - RING_R) - FUEL_EDGE_H);
    lv_obj_set_height(s_fuel_body, LV_MAX(1, FUEL_LOW_Y - y - FUEL_BLEND_H));
    uk_text(s_pct, has_fuel ? "%d %%" : "-- %%", pct);
    uk_color(s_pct, has_fuel && pct >= 20 ? P->pct : P->pct_low);
    // 水温弧、转速标记按各自的 has_ 标志：车不支持的那项不走、不画
    int temp_pm = obd && s->has_coolant ? LV_CLAMP(0, (s->coolant_c - 40) * 1000 / 80, 1000) : 0;
    if (temp_pm != s_temp_pm) {
        s_temp_pm = temp_pm;
        lv_obj_invalidate(s_temp_arc);
    }

    bool has_rpm = obd && s->has_rpm;
    int rpm = has_rpm ? LV_CLAMP(0, s->rpm, RPM_MAX) : 0;
    int marker = rpm < RPM_SPLIT
        ? BAR_X + rpm * (BAR_LEFT_W - BAR_MARK_W) / RPM_SPLIT
        : BAR_RIGHT_X + (rpm - RPM_SPLIT) * (BAR_RIGHT_W - BAR_MARK_W) / (RPM_MAX - RPM_SPLIT);
    lv_obj_set_x(s_bar_mark, marker);
    uk_show(s_bar_mark, has_rpm);
}

const dial_t dial_car_liquid = {"liquid", create, update, NULL, NULL, DIAL_MAIN};
