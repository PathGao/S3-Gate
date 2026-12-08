// 汽车 · 白盘大字车速 + 右下指针转速副表：左上大号车速，档位、水温两个胶囊，底部实时/电压胶囊
// 底色纯白，灰色元素不带粉色；红点、红区、指针、绿电池是彩色。
#include <math.h>
#include "uk.h"
#include "app.h"
static lv_obj_t *s_gear;

#define C_BG       0xFFFFFF
#define C_SPEED    0x272727
#define C_UNIT     0xAEAEAE
#define C_PILL     0xF6F6F6
#define C_PILL_LN  0xECECEC
#define C_TEXT     0x4F4F4F
#define C_VOLT     0x515151
#define C_SOFT     0x6B6B6B
#define C_RED_DOT  0xE0203C
#define C_FACE     0xF0F0F0
#define C_FACE_LN  0xE4E4E4
#define C_MAJOR    0xB4B4B4
#define C_MINOR    0xD7D7D7
#define C_REDZONE  0xD8506E
#define C_NUM      0x999999
#define C_RPM_TXT  0x919191
#define C_NUM_RED  0xE03C56
#define C_NEEDLE   0xF01418
#define C_EDGE     0xD7D7D7
#define C_EDGE_RED 0xC54A69
#define C_LIVE     0xB0B8AC
#define C_BATT     0x40C050

enum {
    SUB_X = 321, SUB_Y = 275, SUB_R = 95,
    SCALE_START = 135, SCALE_SWEEP = 270, SCALE_STEPS = 40,   // 0–8（×1000 rpm），每格 200
    MAJOR_IN = 74, MAJOR_OUT = 86, MINOR_IN = 79, MINOR_OUT = 85,
    RED_FROM = 35,            // 7000 起红
    NUM_R = 61,
    NEEDLE_LEN = 77, NEEDLE_W = 3, CAP_R = 8,   // 针宽取奇数：和 7 px 的小圆球同奇偶，圆球两边各凸 2 px，不会一边多一边少
    NEEDLE_TAIL = 15,         // 针尾越过表心反向突出
    BEAD_R = 3, BEAD_AT = 66, // 针前段的小圆球（手表指针那种），离表心 66 px
    MAX_RPM = 8000,
};

static lv_obj_t *s_sub, *s_speed, *s_temp, *s_volt, *s_batt;
static int s_rpm = -2;   // -1：没有转速；-2：还没刷新过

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

// LVGL 角度（0° 在 3 点，顺时针）
static void radial(lv_layer_t *layer, float cx, float cy, float deg, float r0, float r1,
                   int w, uint32_t c, bool round)
{
    float a = deg * 3.14159265f / 180.0f;
    line(layer, cx + r0 * cosf(a), cy + r0 * sinf(a), cx + r1 * cosf(a), cy + r1 * sinf(a), w, c, round);
}

static void dot(lv_layer_t *layer, float x, float y, int r)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(C_NEEDLE);
    d.radius = LV_RADIUS_CIRCLE;
    int cx = lroundf(x), cy = lroundf(y);
    lv_area_t a = {cx - r, cy - r, cx + r, cy + r};
    lv_draw_rect(layer, &d, &a);
}

static void sub_draw(lv_event_t *e)
{
    lv_area_t b;
    lv_obj_get_coords(lv_event_get_target(e), &b);
    lv_layer_t *layer = lv_event_get_layer(e);
    float cx = b.x1 + SUB_X, cy = b.y1 + SUB_Y;

    for (int i = 0; i <= SCALE_STEPS; i++) {
        float deg = SCALE_START + (float)SCALE_SWEEP * i / SCALE_STEPS;
        bool major = i % 5 == 0;
        uint32_t c = i >= RED_FROM ? C_REDZONE : major ? C_MAJOR : C_MINOR;
        radial(layer, cx, cy, deg, major ? MAJOR_IN : MINOR_IN, major ? MAJOR_OUT : MINOR_OUT,
               major ? 3 : 2, c, false);
    }

    if (s_rpm >= 0) {   // 没有 OBD：不画针，只留表心
        float a = (SCALE_START + (float)SCALE_SWEEP * s_rpm / MAX_RPM) * 3.14159265f / 180.0f;
        float ux = cosf(a), uy = sinf(a);
        // 针尾、针尖先取整成像素点，针画的就是这两点的连线。小圆球的圆心只能落在整数像素上，
        // 所以在离表心 BEAD_AT 附近的整数点里挑离这条连线最近的一个：圆球和针共用同一条中线。
        float x1 = lroundf(cx - NEEDLE_TAIL * ux), y1 = lroundf(cy - NEEDLE_TAIL * uy);
        float x2 = lroundf(cx + NEEDLE_LEN * ux), y2 = lroundf(cy + NEEDLE_LEN * uy);
        line(layer, x1, y1, x2, y2, NEEDLE_W, C_NEEDLE, true);
        float lx = x2 - x1, ly = y2 - y1, len = sqrtf(lx * lx + ly * ly);
        float bx = cx + BEAD_AT * ux, by = cy + BEAD_AT * uy, best = 1e9f, px = bx, py = by;
        for (int dy = -2; dy <= 2; dy++)
            for (int dx = -2; dx <= 2; dx++) {
                float qx = lroundf(bx) + dx, qy = lroundf(by) + dy;
                float off = fabsf((qx - x1) * ly - (qy - y1) * lx) / len;       // 离中线
                float along = fabsf((qx - bx) * ux + (qy - by) * uy);           // 沿针偏离 BEAD_AT
                float cost = off + 0.05f * along;
                if (cost < best) best = cost, px = qx, py = qy;
            }
        dot(layer, px, py, BEAD_R);
    }
    dot(layer, cx, cy, CAP_R);
}

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, t);
    return l;
}

// 左对齐：(x, y) 是左边缘、竖直中心
static lv_obj_t *text_left(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_LEFT_MID, x, y - UK_C);
    lv_label_set_text(l, t);
    return l;
}

static void scale(lv_obj_t *o, int s, bool left)   // 等比，只许 231..281（90%–110%）
{
    lv_obj_set_style_transform_pivot_x(o, left ? 0 : lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(o, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(o, LV_CLAMP(231, s, 281), 0);
}

static lv_obj_t *pill(lv_obj_t *p, int x1, int y1, int x2, int y2)
{
    lv_obj_t *o = uk_box(p, x2 - x1, y2 - y1, (y2 - y1) / 2, C_PILL, C_PILL_LN, LV_ALIGN_TOP_LEFT, x1, y1);
    lv_obj_set_style_border_width(o, 2, 0);
    return o;
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_CENTER, 0, 0);

    // 右边缘两段细弧：上灰、下红（固定装饰）
    lv_obj_set_style_arc_rounded(uk_arc(p, 228, 3, 320, 16, C_EDGE, C_EDGE), false, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(uk_arc(p, 227, 3, 19, 17, C_EDGE_RED, C_EDGE_RED), false, LV_PART_MAIN);

    s_speed = text_left(p, &font_ms6_105, C_SPEED, 72, 118, "--");
    lv_obj_t *unit = text_left(p, &font_cnb_12, C_UNIT, 82, 182, "KM/H");
    lv_obj_set_style_text_letter_space(unit, 3, 0);

    // 档位胶囊、水温胶囊（右边红点）
    pill(p, 80, 221, 198, 267);
    s_gear = text_at(p, &font_mb_28, C_TEXT, 139, 245, "--");
    pill(p, 80, 278, 211, 325);
    s_temp = uk_numunit(p, &font_mb_28, &font_cnb_12, C_TEXT, C_TEXT, LV_ALIGN_LEFT_MID, 100, 302 - UK_C);
    lv_obj_set_style_pad_column(s_temp, 1, 0);
    // 「°」是上标：单位贴顶
    lv_obj_set_flex_align(s_temp, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    scale(s_temp, 236, true);
    uk_dot(p, 5, C_RED_DOT, LV_ALIGN_CENTER, 191 - UK_C, 300 - UK_C);

    // 转速副表
    lv_obj_t *face = uk_box(p, 2 * SUB_R, 2 * SUB_R, LV_RADIUS_CIRCLE, C_FACE, C_FACE_LN,
                            LV_ALIGN_CENTER, SUB_X - UK_C, SUB_Y - UK_C);
    lv_obj_set_style_border_width(face, 2, 0);
    for (int i = 1; i <= 8; i++) {
        float a = (SCALE_START + SCALE_SWEEP * i / 8.0f) * 3.14159265f / 180.0f;
        char n[2] = {(char)('0' + i), 0};
        text_at(p, &font_cnb_12, i >= 7 ? C_NUM_RED : C_NUM,
                SUB_X + (int)lroundf(NUM_R * cosf(a)), SUB_Y + (int)lroundf(NUM_R * sinf(a)), n);
    }
    lv_obj_t *rpm = text_at(p, &font_cnb_10, C_RPM_TXT, 324, 322, "x1000 RPM");
    lv_obj_set_style_text_letter_space(rpm, 1, 0);
    s_sub = lv_obj_create(p);
    lv_obj_remove_style_all(s_sub);
    lv_obj_remove_flag(s_sub, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_sub, UK_W, UK_W);
    lv_obj_center(s_sub);
    lv_obj_add_event_cb(s_sub, sub_draw, LV_EVENT_DRAW_MAIN, NULL);

    // 底部胶囊：点「实时」电池 电压
    pill(p, 128, 399, 348, 440);
    // 圈注对齐：四样东西竖直中心都落在胶囊中线 419.5，整组左右留白相等
    uk_dot(p, 3, C_LIVE, LV_ALIGN_CENTER, 157 - UK_C, 420 - UK_C);
    scale(text_at(p, &font_cn_20, C_SOFT, 201, 421, "实时"), 231, false);
    // 汽车蓄电池（公共画法），电量按电瓶电压
    s_batt = uk_batt(p, UK_BATT_LINE | UK_BATT_POSTS, 14, 11, C_BATT, UK_BATT_NO_DIM);
    lv_obj_align(s_batt, LV_ALIGN_TOP_LEFT, 254, 414);
    s_volt = text_left(p, &font_mb_20, C_VOLT, 276, 420, "--");
    scale(s_volt, 236, true);
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    // OBD 各项按自己的 has_ 标志显示：车不支持的那项「--」，指针不画
    bool obd = s->obd_connected;
    bool has_bv = obd && s->has_batt_v;
    uk_batt_set(s_batt, uk_batt_pct_12v(has_bv, s->batt_v));
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
    if (obd && s->has_coolant) {
        char t[8];
        snprintf(t, sizeof t, "%d", s->coolant_c);
        uk_numunit_set(s_temp, t, "°");
    } else {
        uk_numunit_set(s_temp, "--", "");
    }
    if (has_bv) uk_text(s_volt, "%.1fV", s->batt_v);
    else uk_text(s_volt, "--");
    int rpm = obd && s->has_rpm ? LV_CLAMP(0, s->rpm, MAX_RPM) : -1;
    if (rpm != s_rpm) {
        s_rpm = rpm;
        lv_obj_invalidate(s_sub);
    }
}

const dial_t dial_car_subdial = {"subdial", create, update, NULL, NULL, DIAL_MAIN};
