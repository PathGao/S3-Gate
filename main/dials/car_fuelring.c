// 汽车 · 电量进度环：整圈底槽，绿色进度从 12 点顺时针随油量/电量走，中间大号百分比，下面续航（没有数据时显示 --）
#include <stdio.h>
#include <string.h>
#include "uk.h"
#include "app.h"

#define C_TRACK 0x2A3150
#define C_FILL  0x14EE5E
#define C_TEXT  0xACC2F2

enum {
    RING_R = 219, RING_W = 19, RING_START = 266,
    NUM_SCALE = 231, NUM_LS = 3, NUM_Y = 192, PCT_W = 65, PCT_Y = 207, GAP = 4, MID_X = 234,
    RANGE_MID = 238, RANGE_Y = 311, BOLT_GAP = 7, BOLT_W = 21, BOLT_Y = 308,
};

static lv_obj_t *s_ring, *s_num, *s_pct, *s_range, *s_bolt;

static lv_obj_t *line(lv_obj_t *p, const lv_point_precise_t *pts, int n, int w, uint32_t c)
{
    lv_obj_t *l = lv_line_create(p);
    lv_line_set_points(l, pts, n);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(c), 0);
    lv_obj_set_style_line_rounded(l, true, 0);
    return l;
}

// 空心椭圆环（百分号的两个圈）
static void ring_box(lv_obj_t *p, int x, int y, int w, int h, int bw, uint32_t c)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(c), 0);
    lv_obj_set_style_border_width(o, bw, 0);
}

static void draw_bolt(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    // 上半是斜平行四边形，下半从横档右端收到底尖，各拆成两个三角形；第二个三角形略压过第一个的斜边，免得抗锯齿留缝
    static const float tri[4][3][2] = {
        {{12, 4}, {18, 4}, {6, 20}}, {{18.6f, 3.4f}, {5.4f, 20.6f}, {15, 20}},
        {{12, 14}, {26, 14}, {16, 32}}, {{26.6f, 13.6f}, {15.6f, 32.6f}, {19, 31}},
    };
    lv_draw_triangle_dsc_t t;
    lv_draw_triangle_dsc_init(&t);
    t.color = lv_color_hex(C_FILL);
    for (int i = 0; i < 4; i++) {
        for (int k = 0; k < 3; k++) t.p[k] = (lv_point_precise_t){a.x1 + tri[i][k][0], a.y1 + tri[i][k][1]};
        lv_draw_triangle(lv_event_get_layer(e), &t);
    }
}

// 续航文字和闪电按当前字宽整体居中
static void range_set(const char *t)
{
    if (strcmp(lv_label_get_text(s_range), t) == 0) return;
    lv_label_set_text(s_range, t);
    lv_point_t sz;
    lv_text_get_size(&sz, t, &font_cnb_32, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int vw = sz.x * NUM_SCALE / 256, left = RANGE_MID - (vw + BOLT_GAP + BOLT_W) / 2;
    lv_obj_set_x(s_range, left + vw - sz.x);
    lv_obj_set_pos(s_bolt, left + vw + BOLT_GAP - 6, BOLT_Y);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, 0x000000, 0, LV_ALIGN_CENTER, 0, 0);
    s_ring = uk_arc(p, RING_R, RING_W, RING_START, 360, C_TRACK, C_FILL);
    lv_obj_set_style_arc_rounded(s_ring, false, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(s_ring, false, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(s_ring, RING_W - 1, LV_PART_INDICATOR);   // 绿色比底槽窄 1 px

    // 数字和百分号一行，整体居中（位置在 update 里按数字宽度算）。
    // 数字用 font_smd_122（Liberation Sans 加粗），字高 86；
    // 字距 73 px：字体步进 70，加 3 px 正字距。
    s_num = uk_label(p, &font_smd_122, C_TEXT, LV_ALIGN_TOP_LEFT, 0, NUM_Y);
    lv_obj_set_style_text_letter_space(s_num, NUM_LS, 0);

    // 百分号：比数字细很多，用两个椭圆环和一条斜线画
    s_pct = lv_obj_create(p);
    lv_obj_remove_style_all(s_pct);
    lv_obj_set_size(s_pct, PCT_W, 66);
    ring_box(s_pct, 1, 0, 29, 31, 5, C_TEXT);
    ring_box(s_pct, 35, 33, 29, 31, 5, C_TEXT);
    static const lv_point_precise_t slash[] = {{3, 63}, {62, 2}};
    line(s_pct, slash, 2, 5, C_TEXT);

    // 续航：Noto Sans SC Bold 32 等比缩到 90%，没有数据显示「-- km」。
    // 「文字 + 闪电」整体居中，位置在 range_set 里按字宽排
    s_range = uk_label(p, &font_cnb_32, C_TEXT, LV_ALIGN_TOP_LEFT, 0, RANGE_Y);
    lv_obj_set_style_transform_pivot_x(s_range, lv_pct(100), 0);
    lv_obj_set_style_transform_pivot_y(s_range, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(s_range, NUM_SCALE, 0);

    // 闪电：实心，形状见 draw_bolt
    s_bolt = lv_obj_create(p);
    lv_obj_remove_style_all(s_bolt);
    lv_obj_set_size(s_bolt, 28, 34);
    lv_obj_add_event_cb(s_bolt, draw_bolt, LV_EVENT_DRAW_MAIN, NULL);
    range_set("-- km");
}

static void update(const ride_state_t *s)
{
    char t[16];
    if (s->range_km >= 0) snprintf(t, sizeof t, "%d km", s->range_km);
    else snprintf(t, sizeof t, "-- km");
    range_set(t);
    if (s->has_fuel) {
        int v = LV_CLAMP(0, s->fuel_pct, 100);
        uk_arc_set(s_ring, v * 10);
        uk_text(s_num, "%d", v);
    } else {
        uk_arc_set(s_ring, 0);
        uk_text(s_num, "--");
    }
    // 按字宽把「数字 + 百分号」整体居中
    lv_point_t sz;
    lv_text_get_size(&sz, lv_label_get_text(s_num), &font_smd_122, NUM_LS, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int left = MID_X - (sz.x + GAP + PCT_W) / 2;
    lv_obj_set_pos(s_num, left, NUM_Y);
    lv_obj_set_pos(s_pct, left + sz.x + GAP, PCT_Y);
}

const dial_t dial_car_fuelring = {"fuelring", create, update, NULL, NULL, DIAL_MAIN};
