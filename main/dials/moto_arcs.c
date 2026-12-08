#include "uk.h"
#include "app.h"
#include "sys.h"
#include <math.h>

// 时钟：Montserrat SemiBold 14（比思源黑体 Normal 粗、圆），main/fonts/font_lbl_msb_14.c
LV_FONT_DECLARE(font_lbl_msb_14);

#define BG             0x020604
#define BLUE           0x35ABF2
#define BLUETOOTH_BLUE 0x7CC0F4
#define RADAR_GREEN    0x70E2B8
#define WHITE          0xF3FAF8
#define GREY           0x8E9494
#define SOFT_GREY      0x9CA6AA
#define ELEC_GREY      0x8CA690
#define COUNT_GREY     0x787E7E
#define ICON_OFF       0x3F5258   // 蓝牙没连、GPS 没信号时的图标灰

// 正圆对称布局（圆心 UK_C, UK_C）；上下双弧各 150°，左右 30° 留给蓝牙与雷达状态。
enum {
    TRACK_R = 180,
    TICK_R = 194,
    LABEL_R = 204,
    SPEED_START = 194,
    SPEED_SWEEP = 152,
    CURRENT_START = 14,
    CURRENT_SWEEP = 152,
};

static lv_obj_t *s_speed_arc, *s_speed_band, *s_speed, *s_max;
static lv_obj_t *s_clock, *s_diff, *s_md, *s_sats, *s_icons;
static bool s_bt_on, s_gps_on;   // 状态图标现在画的样子，变了才重画
static lv_obj_t *s_speed_marks[9];   // 0..80 标号；蓝光带覆盖到的那几个提亮
static lv_obj_t *s_phone, *s_voltage, *s_electrical, *s_arrow, *s_dist, *s_dist_compact;

static lv_obj_t *label_center(lv_obj_t *p, const lv_font_t *font, uint32_t color, int x, int y)
{
    return uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
}

static lv_obj_t *label_left(lv_obj_t *p, const lv_font_t *font, uint32_t color, int x, int y)
{
    lv_obj_t *o = uk_label(p, font, color, LV_ALIGN_LEFT_MID, x, y - UK_C);
    lv_obj_set_style_text_align(o, LV_TEXT_ALIGN_LEFT, 0);
    return o;
}

static lv_obj_t *label_right(lv_obj_t *p, const lv_font_t *font, uint32_t color, int right_x, int y)
{
    lv_obj_t *o = uk_label(p, font, color, LV_ALIGN_RIGHT_MID, right_x - UK_W, y - UK_C);
    lv_obj_set_style_text_align(o, LV_TEXT_ALIGN_RIGHT, 0);
    return o;
}

// 4a：仅允许等比缩放 90%–110%（231–281），pivot 对齐文字锚点。
static void scale_text(lv_obj_t *o, int zoom, int32_t pivot_x)
{
    lv_obj_set_style_transform_pivot_x(o, pivot_x, 0);
    lv_obj_set_style_transform_pivot_y(o, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(o, zoom, 0);
}

static lv_obj_t *arc(lv_obj_t *p, int x, int y, int r, int w, int start, int sweep,
                     uint32_t track, uint32_t fill)
{
    lv_obj_t *o = uk_arc(p, r, w, start, sweep, track, fill);
    lv_obj_align(o, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_obj_set_style_arc_rounded(o, false, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(o, false, LV_PART_INDICATOR);
    return o;
}

typedef struct {
    int start, sweep, blocks, subdivisions, first, increment;
} scale_t;

// 上半圈每 2 km/h 一根短刻度（无中刻度），下半圈每格 10 分、第 5 根为中刻度。
static const scale_t speed_scale   = {SPEED_START,   SPEED_SWEEP,   8, 5,  0,   10};
static const scale_t current_scale = {CURRENT_START, CURRENT_SWEEP, 4, 10, 100, -25};

static void draw_tick(lv_layer_t *layer, const lv_area_t *area, float angle,
                      int len, int width, lv_opa_t opa)
{
    float a = angle * 0.01745329252f;
    float dx = cosf(a);
    float dy = sinf(a);
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = lv_color_hex(WHITE);
    line.opa = opa;
    line.width = width;
    line.p1.x = area->x1 + UK_C + (int)lroundf(TICK_R * dx);
    line.p1.y = area->y1 + UK_C + (int)lroundf(TICK_R * dy);
    line.p2.x = area->x1 + UK_C + (int)lroundf((TICK_R - len) * dx);
    line.p2.y = area->y1 + UK_C + (int)lroundf((TICK_R - len) * dy);
    lv_draw_line(layer, &line);
}

static void draw_ticks(lv_event_t *e)
{
    lv_area_t area;
    lv_obj_get_coords(lv_event_get_target(e), &area);
    const scale_t *scale = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    int total = scale->blocks * scale->subdivisions;
    for (int i = 0; i <= total; i++) {
        float angle = scale->start + (float)scale->sweep * i / total;
        int rem = i % scale->subdivisions;
        bool major = rem == 0;
        bool middle = scale->subdivisions % 2 == 0 && rem == scale->subdivisions / 2;
        // 半透明白：落在黑底上是暗灰，落在蓝光带里变成浅蓝白。
        int len = major ? 10 : middle ? 7 : 4;
        lv_opa_t opa = major ? 105 : middle ? 80 : 55;
        draw_tick(layer, &area, angle, len, major ? 2 : 1, opa);
    }
}

static void create_scale(lv_obj_t *p, const scale_t *scale)
{
    lv_obj_t *marks = lv_obj_create(p);
    lv_obj_remove_style_all(marks);
    lv_obj_remove_flag(marks, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(marks, UK_W, UK_W);
    lv_obj_center(marks);
    lv_obj_add_event_cb(marks, draw_ticks, LV_EVENT_DRAW_MAIN, (void *)scale);

    for (int i = 0; i <= scale->blocks; i++) {
        float angle = scale->start + (float)scale->sweep * i / scale->blocks;
        float a = angle * 0.01745329252f;
        int x = UK_C + (int)lroundf(LABEL_R * cosf(a));
        int y = UK_C + (int)lroundf(LABEL_R * sinf(a));
        int value = scale->first + i * scale->increment;
        // 标号同刻度：半透明白，黑底上约 (105,110,110)；落进蓝光带的在 update 里提亮。
        lv_obj_t *number = label_center(p, &font_mm_10, WHITE, x, y);
        lv_obj_set_style_text_opa(number, 110, 0);
        if (scale == &speed_scale) s_speed_marks[i] = number;
        uk_text(number, "%d", value);
    }
}

// 状态图标：左边蓝牙（连上：蓝色符文两侧各一个小三角；没连：灰色符文、没有小三角），
// 右边 GPS（广播图标 + 数字，和 fullring 同位置一样是 GPS 卫星数）：
// 换成通用的定位针图标，手机 GPS 有效时绿色、否则灰色，旁边是卫星数，没有显示「--」。
enum { BT_X = 47, BT_Y = UK_C - 2, GPS_X = 420, GPS_Y = UK_C - 2 };

static void tri(lv_layer_t *L, lv_color_t c, float x0, float y0, float x1, float y1, float x2, float y2)
{
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color = c;
    d.opa = LV_OPA_COVER;
    d.p[0] = (lv_point_precise_t){x0, y0};
    d.p[1] = (lv_point_precise_t){x1, y1};
    d.p[2] = (lv_point_precise_t){x2, y2};
    lv_draw_triangle(L, &d);
}

static void disc(lv_layer_t *L, lv_color_t c, int cx, int cy, int r)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = c;
    d.radius = LV_RADIUS_CIRCLE;
    lv_area_t a = {cx - r, cy - r, cx + r, cy + r};
    lv_draw_rect(L, &d, &a);
}

static void draw_icons(lv_event_t *e)
{
    lv_layer_t *L = lv_event_get_layer(e);
    if (s_bt_on) {   // 小三角尖朝外，离符文 4 px
        lv_color_t c = lv_color_hex(BLUETOOTH_BLUE);
        tri(L, c, BT_X - 8.5f, BT_Y - 3.5f, BT_X - 8.5f, BT_Y + 3.5f, BT_X - 12.5f, BT_Y);
        tri(L, c, BT_X + 8.5f, BT_Y - 3.5f, BT_X + 8.5f, BT_Y + 3.5f, BT_X + 12.5f, BT_Y);
    }
    // 定位针：圆头半径 7、尖朝下，中间挖一个半径 3 的孔
    lv_color_t g = lv_color_hex(s_gps_on ? RADAR_GREEN : ICON_OFF);
    disc(L, g, GPS_X, GPS_Y - 4, 7);
    tri(L, g, GPS_X - 6.1f, GPS_Y - 0.5f, GPS_X + 6.1f, GPS_Y - 0.5f, GPS_X, GPS_Y + 10);
    disc(L, lv_color_hex(BG), GPS_X, GPS_Y - 4, 3);
}

static void create_status(lv_obj_t *p)
{
    static const lv_point_precise_t bluetooth[] = {
        {0, 3}, {10, 14}, {5, 18}, {5, 0}, {10, 4}, {0, 15},
    };
    s_phone = lv_line_create(p);
    lv_line_set_points(s_phone, bluetooth, sizeof bluetooth / sizeof bluetooth[0]);
    lv_obj_align(s_phone, LV_ALIGN_CENTER, BT_X - UK_C, BT_Y - UK_C);
    lv_obj_set_style_line_width(s_phone, 2, 0);
    lv_obj_set_style_line_rounded(s_phone, true, 0);

    s_icons = lv_obj_create(p);
    lv_obj_remove_style_all(s_icons);
    lv_obj_remove_flag(s_icons, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_icons, UK_W, UK_W);
    lv_obj_add_event_cb(s_icons, draw_icons, LV_EVENT_DRAW_MAIN, NULL);

    s_sats = label_center(p, &font_cnb_11, COUNT_GREY, 445, GPS_Y);
    uk_text(s_sats, "--");
}

static void draw_face_gradient(lv_event_t *e)
{
    lv_area_t box;
    lv_obj_get_coords(lv_event_get_target(e), &box);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_fill_dsc_t fill;
    lv_draw_fill_dsc_init(&fill);
    // 中线配色：绿底从圆心下约 13 px 起渐亮，到底弧内缘约 (40,83,42)，前段慢后段快，R≈B≈0.55G。
    enum { INNER_R = TRACK_R - 1, FADE_START = 13, FADE_HEIGHT = INNER_R - FADE_START };
    for (int dy = FADE_START; dy < INNER_R; dy++) {
        int dx = (int)sqrtf((float)(INNER_R * INNER_R - dy * dy));
        int y = box.y1 + UK_C + dy;
        float t = powf((float)(dy - FADE_START) / FADE_HEIGHT, 1.3f);
        int g = 5 + (int)lroundf(78 * t);
        fill.color = lv_color_make(g * 11 / 20, g, g * 11 / 20);
        lv_area_t row = {box.x1 + UK_C - dx, y, box.x1 + UK_C + dx, y};
        lv_draw_fill(layer, &fill, &row);
    }
}

static void create(lv_obj_t *p)
{
    lv_obj_t *face = uk_box(p, UK_W, UK_W, 0, BG, 0, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_event_cb(face, draw_face_gradient, LV_EVENT_DRAW_MAIN, NULL);

    s_speed_band = arc(p, UK_C, UK_C, 215, 37, SPEED_START, SPEED_SWEEP, 0, BLUE);
    lv_obj_set_style_arc_opa(s_speed_band, 115, LV_PART_INDICATOR);
    s_speed_arc = arc(p, UK_C, UK_C, TRACK_R, 10, SPEED_START, SPEED_SWEEP, 0x223238, BLUE);
    lv_obj_set_style_arc_width(s_speed_arc, 2, LV_PART_MAIN);
    arc(p, UK_C, UK_C, TRACK_R, 2, CURRENT_START, CURRENT_SWEEP, 0x4E7354, 0x4E7354);
    create_scale(p, &speed_scale);
    create_scale(p, &current_scale);
    create_status(p);

    s_clock = label_center(p, &font_lbl_msb_14, SOFT_GREY, UK_C, 108);
    uk_text(s_clock, "--:--");

    s_speed = label_center(p, &font_bc_140, WHITE, UK_C, 192);

    static const char *const names[] = {"MAX", "DIFF", "M/D"};
    static const char *const units[] = {"km/h", "V", "V"};
    for (int i = 0; i < 3; i++) {
        int y = 266 + i * 20;
        lv_obj_t *name = label_left(p, &font_cnb_14, GREY, 162, y);
        scale_text(name, 276, 0);
        uk_text(name, "%s", names[i]);

        lv_obj_t *unit = label_right(p, &font_cnb_14, GREY, 304, y);
        scale_text(unit, i == 0 ? 246 : 276, lv_pct(100));
        uk_text(unit, "%s", units[i]);

        lv_obj_t *value = label_left(p, &font_cnb_14, WHITE, 210, y);
        uk_text(value, "--");
        if (i == 0) s_max = value;
        if (i == 1) s_diff = value;
        if (i == 2) s_md = value;
    }

    s_voltage = label_center(p, &font_bc_40, WHITE, UK_C, 347);
    uk_text(s_voltage, "--");
    s_electrical = label_center(p, &font_cn_14, ELEC_GREY, UK_C, 377);
    scale_text(s_electrical, 231, lv_pct(50));
    uk_text(s_electrical, "-- A  /  -- V");

    s_arrow = uk_arrow(p, 34, 37, 0.9f);
    lv_obj_align(s_arrow, LV_ALIGN_CENTER, 154 - UK_C, 353 - UK_C);
    uk_arrow_style_t style = uk_arrow_default_style;
    style.round_cap = true;
    uk_arrow_set_style(s_arrow, &style);
    s_dist = uk_numunit(p, &font_rc_40, &font_cn_24, WHITE, GREY,
                        LV_ALIGN_CENTER, 258 - UK_C, 353 - UK_C);
    s_dist_compact = uk_numunit(p, &font_cn_24, &font_cn_24, WHITE, GREY,
                                LV_ALIGN_CENTER, 260 - UK_C, 353 - UK_C);
    uk_show(s_arrow, false);
    uk_show(s_dist, false);
    uk_show(s_dist_compact, false);
}

static void update(const ride_state_t *s)
{
    struct tm now;
    if (sys_clock(&now)) uk_text(s_clock, "%02d:%02d", now.tm_hour, now.tm_min);
    else uk_text(s_clock, "--:--");

    bool ok = uk_speed_ok(s);
    int speed = uk_speed(s);
    uk_text(s_speed, ok ? "%d" : "--", speed);
    int progress = !ok || speed <= 0 ? 0 : speed >= 80 ? 1000 : speed * 1000 / 80;
    uk_arc_set(s_speed_arc, progress);
    uk_arc_set(s_speed_band, progress);
    // 光带内的标号约 (160,190,205)，光带外约 (105,110,110)
    for (int i = 0; i < 9; i++) {
        lv_opa_t opa = progress > 0 && speed >= i * 10 ? 165 : 110;
        if (lv_obj_get_style_text_opa(s_speed_marks[i], 0) != opa)
            lv_obj_set_style_text_opa(s_speed_marks[i], opa, 0);
    }

    int max_v = s->max_kmh > 0 ? (int)lroundf(s->max_kmh) : s->stat_max_kmh;
    uk_text(s_max, max_v > 0 ? "%d" : "--", max_v);

    lv_color_t phone = lv_color_hex(s->phone_connected ? BLUETOOTH_BLUE : ICON_OFF);
    if (!lv_color_eq(lv_obj_get_style_line_color(s_phone, 0), phone))
        lv_obj_set_style_line_color(s_phone, phone, 0);
    bool gps = uk_gps_ok(s);
    if (s->phone_connected != s_bt_on || gps != s_gps_on) {
        s_bt_on = s->phone_connected;
        s_gps_on = gps;
        lv_obj_invalidate(s_icons);
    }
    uk_text(s_sats, gps && s->gps_sats >= 0 ? "%d" : "--", s->gps_sats);

    bool nav = s->nav_active;
    uk_show(s_arrow, nav);
    // 距离达到 1000 km 时切小号原生字体，保证不撞左箭头、不出底弧。
    bool compact_dist = s->nav_dist_m >= 1000000;
    uk_show(s_dist, nav && !compact_dist);
    uk_show(s_dist_compact, nav && compact_dist);
    uk_show(s_voltage, !nav);
    uk_show(s_electrical, !nav);
    if (nav) {
        int deg;
        uk_arw_t kind = uk_nav_arrow(s, &deg);
        uk_arrow_set(s_arrow, kind, deg, WHITE, GREY);
        char num[12];
        const char *unit;
        uk_dist(s->nav_dist_m, num, sizeof num, &unit);
        uk_numunit_set(compact_dist ? s_dist_compact : s_dist, num, unit);
    }
}

const dial_t dial_moto_arcs = {"arcs", create, update, NULL, NULL, DIAL_MAIN};
