// 摩托 · 橙色整圈刻度环：上半圈车速刻度 0–80，下半圈 0–100。下半圈本来该是车的电池百分比，摩托这边没有，
// 改接仪表本机电量（AXP2101 电量计，ride_state.sys_batt_pct），大读数左边标「表电」、右边「%」，读不到是「--」。
// 走过的那段：内侧一条亮橙粗弧，外侧刻度带铺一层越往前越亮的棕橙，刻度和数字变暖色；没走到的刻度是灰的。
// 中间时间、大号车速、MAX/DIFF/M/D 三行、下方大读数和电流/电压，左边蓝牙、右边 GPS 卫星数。
// 没有的数据（压差、M/D、电流、电压）显示「--」，位置照留。卫星数来自手机 GPS（#SG）。
#include <math.h>
#include <time.h>
#include "uk.h"
#include "app.h"
#include "sys.h"

// 时钟：Montserrat SemiBold 14（比思源黑体 Normal 粗），main/fonts/font_lbl_msb_14.c
LV_FONT_DECLARE(font_lbl_msb_14);

#define C_BG      0x07090A
#define C_BORDER  0x2E3031
#define C_TRACK   0x3D2110
#define C_ARC_U   0xFF7626
#define C_ARC_D   0xFF6738
#define C_TICK_ON 0xD86C36
#define C_MINOR_ON 0xC06A40
#define C_TICK_OFF 0x64696B
#define C_MINOR_OFF 0x2E3335
#define C_LBL_OFF 0x6A7176
#define C_GLOW    0x582518
#define C_WHITE   0xFFFFFF
#define C_SPEED   0xF4F8F8
#define C_LABEL   0x7C878D
#define C_UNIT    0x9BA0A8
#define C_TIME    0x969B9D
#define C_SUB     0x9CA0A6
#define C_BT      0x5ABAFC
#define C_BT_OFF  0x3A3F44
#define C_GPS     0x49E198

enum {
    STEP = 19,            // 一大格 19°，8 大格
    MAJORS = 8,
    U_START = 194,        // 上半圈 0 在 194°，顺时针走到 346°
    D_START = 166,        // 下半圈 0 在 166°，逆时针走到 14°
    ARC_R = 191, ARC_W = 12,
    BAND_R = 232, BAND_W = 41,
    TICK_R = 207, TICK_L = 10, MINOR_L = 5,
    LABEL_R = 217,
    SPEED_MAX = 80,
};

static lv_obj_t *s_draw, *s_time, *s_speed, *s_max, *s_sats, *s_batt;
static lv_obj_t *s_lbl_u[MAJORS + 1], *s_lbl_d[MAJORS / 2 + 1];
static int s_fill_u = -1, s_fill_d = 0;   // 两半圈各走了多少度（0..152）：上 = 车速，下 = 仪表电量
static bool s_bt;
static bool s_gps;   // 手机 GPS（#SG）5 秒内更新过，图标绿；否则灰（同蓝牙灭灯色）

static float rad(float d) { return d * 3.14159265f / 180.0f; }

static uint32_t mix(uint32_t a, uint32_t b, int t255)
{
    return lv_color_to_u32(lv_color_mix(lv_color_hex(b), lv_color_hex(a), (uint8_t)t255)) & 0xFFFFFF;
}

static void arc_at(lv_layer_t *layer, int cx, int cy, int r, int w, int a0, int a1, uint32_t c)
{
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = cx;
    d.center.y = cy;
    d.radius = r;
    d.width = w;
    d.start_angle = a0;
    d.end_angle = a1;
    d.color = lv_color_hex(c);
    lv_draw_arc(layer, &d);
}

static void line_at(lv_layer_t *layer, float x1, float y1, float x2, float y2, int w, uint32_t c, bool round)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1 = (lv_point_precise_t){x1, y1};
    d.p2 = (lv_point_precise_t){x2, y2};
    d.width = w;
    d.color = lv_color_hex(c);
    d.round_start = round;
    d.round_end = round;
    lv_draw_line(layer, &d);
}

// 半圈：dir = 1 顺时针（上），-1 逆时针（下）
static void half_draw(lv_layer_t *layer, int cx, int cy, int start, int dir, int fill, uint32_t c_arc,
                      uint32_t band0, uint32_t band1)
{
    int sweep = STEP * MAJORS;
    // 刻度带：走过的部分逐度铺色，越往前越亮
    for (int d = 0; d < fill; d++) {
        int a = start + dir * d;
        uint32_t c = mix(band0, band1, d * 255 / sweep);
        int a0 = dir > 0 ? a : a - 2, a1 = dir > 0 ? a + 2 : a;
        if (d + 1 >= fill) { a0 = dir > 0 ? a : a - 1; a1 = dir > 0 ? a + 1 : a; }
        arc_at(layer, cx, cy, BAND_R, BAND_W, a0, a1, c);
    }
    // 没走到的那段：细暗线
    if (fill < sweep) {
        int a0 = start + dir * fill, a1 = start + dir * sweep;
        arc_at(layer, cx, cy, ARC_R - 1, 3, LV_MIN(a0, a1), LV_MAX(a0, a1), C_TRACK);
    }
    // 亮橙粗弧
    if (fill > 0) {
        int a0 = start, a1 = start + dir * fill;
        arc_at(layer, cx, cy, ARC_R, ARC_W, LV_MIN(a0, a1), LV_MAX(a0, a1), c_arc);
    }
    // 刻度：每大格 5 小格
    for (int i = 0; i <= MAJORS * 5; i++) {
        float off = STEP * i / 5.0f;
        bool major = i % 5 == 0, on = off <= fill + 0.01f;
        float t = rad(start + dir * off);
        int len = major ? TICK_L : MINOR_L;
        uint32_t c = major ? (on ? C_TICK_ON : C_TICK_OFF) : (on ? C_MINOR_ON : C_MINOR_OFF);
        line_at(layer, cx + (TICK_R - len) * cosf(t), cy + (TICK_R - len) * sinf(t),
                cx + TICK_R * cosf(t), cy + TICK_R * sinf(t), major ? 2 : 1, c, false);
    }
}

// 蓝牙符号和 GPS 图标
static void icons_draw(lv_layer_t *layer)
{
    uint32_t bt = s_bt ? C_BT : C_BT_OFF;
    static const float p[][2] = {{27.9f, 226.4f}, {41.3f, 238.0f}, {34.6f, 244.3f}, {34.6f, 222.9f},
                                 {41.3f, 229.2f}, {27.9f, 240.8f}};
    for (int i = 0; i < 5; i++) line_at(layer, p[i][0], p[i][1], p[i + 1][0], p[i + 1][1], 2, bt, true);
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = lv_color_hex(bt);
    r.radius = LV_RADIUS_CIRCLE;
    lv_area_t a1 = {27, 232, 29, 234}, a2 = {41, 232, 43, 234};
    lv_draw_rect(layer, &r, &a1);
    lv_draw_rect(layer, &r, &a2);

    uint32_t gps = s_gps ? C_GPS : C_BT_OFF;
    arc_at(layer, 432, 233, 11, 3, 137, 403, gps);
    arc_at(layer, 432, 233, 6, 3, 139, 401, gps);
    lv_draw_triangle_dsc_t tr;
    lv_draw_triangle_dsc_init(&tr);
    tr.color = lv_color_hex(gps);
    tr.p[0] = (lv_point_precise_t){432, 237};
    tr.p[1] = (lv_point_precise_t){428, 245};
    tr.p[2] = (lv_point_precise_t){436, 245};
    lv_draw_triangle(layer, &tr);
}

static void dial_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    int cx = (a.x1 + a.x2 + 1) / 2, cy = (a.y1 + a.y2 + 1) / 2;
    arc_at(layer, cx, cy, UK_C, 2, 0, 360, C_BORDER);
    half_draw(layer, cx, cy, U_START, 1, LV_MAX(s_fill_u, 0), C_ARC_U, 0x130E0A, 0x7C3C18);
    half_draw(layer, cx, cy, D_START, -1, s_fill_d, C_ARC_D, 0x130B0C, 0x823219);
    icons_draw(layer);
}

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *font, uint32_t color, int x, int y, const char *text)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(label, text);
    return label;
}

// 左对齐或右对齐的文字：(x, y) 是左沿（或右沿）和竖直中心
static lv_obj_t *text_edge(lv_obj_t *p, const lv_font_t *font, uint32_t color, int x, int y, bool right,
                           int width, const char *text)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_width(label, width);
    lv_obj_set_style_text_align(label, right ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT, 0);
    lv_label_set_text(label, text);
    int h = lv_font_get_line_height(font);
    lv_obj_set_pos(label, right ? x - width : x, y - h / 2);
    return label;
}

// 只许等比缩放 90%–110%；pivot 放在对齐的那一边
static void scale_text(lv_obj_t *label, int scale, int pivot_pct)
{
    lv_obj_set_style_transform_pivot_x(label, lv_pct(pivot_pct), 0);
    lv_obj_set_style_transform_pivot_y(label, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(label, LV_CLAMP(231, scale, 281), 0);
}

// 刻度数字：走过的是暖白，越往前越偏橙；没走到的灰
static uint32_t label_color(int off, int fill)
{
    if (off > fill) return C_LBL_OFF;
    return mix(0xE0E4E4, 0xECB096, off * 255 / (STEP * MAJORS));
}

static void ring_label(lv_obj_t **out, lv_obj_t *p, int deg, const char *text)
{
    float t = rad(deg);
    *out = text_at(p, &font_cn_12, C_LBL_OFF, UK_C + (int)lroundf(LABEL_R * cosf(t)),
                   UK_C + (int)lroundf(LABEL_R * sinf(t)), text);
    scale_text(*out, 236, 50);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_CENTER, 0, 0);

    // 下半圈里面一层自上而下变暖的底光：y 252 起，到圆底最亮
    lv_obj_t *glow = uk_box(p, 2 * (ARC_R - ARC_W) + 2, 2 * (ARC_R - ARC_W) + 2, LV_RADIUS_CIRCLE, C_BG, 0,
                            LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_grad_color(glow, lv_color_hex(C_GLOW), 0);
    lv_obj_set_style_bg_grad_dir(glow, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_stop(glow, 141, 0);
    lv_obj_set_style_bg_grad_stop(glow, 255, 0);

    s_draw = lv_obj_create(p);
    lv_obj_remove_style_all(s_draw);
    lv_obj_remove_flag(s_draw, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_draw, UK_W, UK_W);
    lv_obj_center(s_draw);
    lv_obj_add_event_cb(s_draw, dial_draw, LV_EVENT_DRAW_MAIN, NULL);

    static const char *const up[] = {"0", "10", "20", "30", "40", "50", "60", "70", "80"};
    for (int i = 0; i <= MAJORS; i++) ring_label(&s_lbl_u[i], p, U_START + STEP * i, up[i]);
    static const char *const dn[] = {"0", "25", "50", "75", "100"};
    for (int i = 0; i <= MAJORS / 2; i++) ring_label(&s_lbl_d[i], p, D_START - STEP * 2 * i, dn[i]);

    s_time = text_at(p, &font_lbl_msb_14, C_TIME, 232, 101, "--:--");
    lv_obj_set_style_text_letter_space(s_time, 2, 0);

    s_speed = text_at(p, &font_bcs_150, C_SPEED, 234, 189, "--");

    static const char *const name[] = {"MAX", "DIFF", "M/D"};
    static const char *const unit[] = {"km/h", "V", "V"};
    static const int row_y[] = {273, 295, 317};
    for (int i = 0; i < 3; i++) {
        scale_text(text_edge(p, &font_cnb_14, C_LABEL, 160, row_y[i], false, 50, name[i]), 271, 0);
        lv_obj_t *v = text_edge(p, &font_cnb_14, C_WHITE, 211, row_y[i], false, 60, "--");
        scale_text(v, 271, 0);
        if (i == 0) s_max = v;
        scale_text(text_edge(p, &font_cnb_14, C_UNIT, 306, row_y[i], true, 50, unit[i]), 271, 100);
    }

    // 下半圈的大读数：仪表本机电量，左右标签和上面三行同一列，写明是仪表的电，不是车的
    s_batt = text_at(p, &font_bc_40, C_WHITE, 233, 353, "--");
    scale_text(s_batt, 281, 50);
    scale_text(text_edge(p, &font_cnb_14, C_LABEL, 160, 353, false, 50, "表电"), 271, 0);
    scale_text(text_edge(p, &font_cnb_14, C_UNIT, 306, 353, true, 50, "%"), 271, 100);
    scale_text(text_at(p, &font_cn_14, C_SUB, 238, 389, "--A   /   --V"), 266, 50);
    s_sats = text_edge(p, &font_cn_12, C_TIME, 449, 236, false, 20, "--");
}

static void update(const ride_state_t *s)
{
    struct tm now;
    if (sys_clock(&now)) uk_text(s_time, "%02d:%02d", now.tm_hour, now.tm_min);
    else uk_text(s_time, "--:--");

    // GPS 图标旁的卫星数：手机 GPS（#SG），5 秒没更新是「--」
    uk_text(s_sats, uk_gps_ok(s) && s->gps_sats >= 0 ? "%d" : "--", s->gps_sats);

    bool ok = uk_speed_ok(s);
    int v = ok ? LV_CLAMP(0, uk_speed(s), 999) : 0;
    uk_text(s_speed, ok ? "%d" : "--", v);
    // 最高车速：骑行中每次车速仲裁都更新的 max_kmh（ble.c），没有再用导航结束的 #O 统计
    int max_v = s->max_kmh > 0 ? (int)lroundf(s->max_kmh) : s->stat_ms ? s->stat_max_kmh : -1;
    uk_text(s_max, max_v > 0 ? "%d" : "--", max_v);

    // 下半圈：仪表本机电量（sys.c 每 2 秒从电源芯片读），电池没接或读不到是「--」、不走
    int pct = s->sys_batt ? LV_CLAMP(0, s->sys_batt_pct, 100) : -1;
    uk_text(s_batt, pct >= 0 ? "%d" : "--", pct);
    int fill_d = pct > 0 ? pct * STEP * MAJORS / 100 : 0;

    int fill = LV_MIN(v, SPEED_MAX) * STEP * MAJORS / SPEED_MAX;
    bool bt = s->phone_connected;
    bool gps = uk_gps_ok(s);
    if (fill != s_fill_u || fill_d != s_fill_d || bt != s_bt || gps != s_gps) {
        s_gps = gps;
        s_fill_u = fill;
        s_fill_d = fill_d;
        s_bt = bt;
        for (int i = 0; i <= MAJORS; i++) uk_color(s_lbl_u[i], label_color(STEP * i, fill));
        for (int i = 0; i <= MAJORS / 2; i++) uk_color(s_lbl_d[i], label_color(STEP * 2 * i, s_fill_d - 1));
        lv_obj_invalidate(s_draw);
    }
}

const dial_t dial_moto_fullring = {"fullring", create, update, NULL, NULL, DIAL_MAIN};
