// 汽车 · 撞色色块：两色有机色块铺底，中间时间、档位、横条、大车速、km/h、油量百分数，外圈细环随车速点亮。
// 两套配色，点一下屏幕切换：0 = 橙蓝（暗紫灰底、色块边缘清楚），1 = 红蓝（黑底、色块边缘柔和）。
// 用一组圆拼成静止的色块（不加动画）。
#include <math.h>
#include "uk.h"
#include "app.h"
#include "sys.h"

#ifndef CAR_CAMO_PAL
#define CAR_CAMO_PAL 0
#endif

typedef struct { int16_t x, y, r; } blob_t;

// 圆心、半径（466 画布）
static const blob_t P0_A[] = {   // 橙（浅，左上和右下）
    {167, 15, 49}, {375, 411, 36}, {275, 457, 35}, {347, 429, 34}, {311, 447, 34}, {57, 89, 31}, {401, 387, 26},
    {41, 113, 21}, {125, 35, 20}, {233, 461, 16}, {77, 67, 14}, {107, 43, 12}, {213, 459, 11}, {415, 367, 11},
    {31, 129, 11}, {249, 437, 9}, {61, 117, 9}, {99, 49, 8}, {135, 49, 8}, {91, 55, 8}, {87, 59, 8}, {379, 377, 8},
    {213, 7, 7}, {213, 13, 7}, {83, 77, 7}, {287, 427, 7}, {231, 447, 7},
};
static const blob_t P0_C[] = {   // 橙（深，右中）
    {453, 179, 54}, {403, 189, 35}, {369, 191, 29}, {343, 193, 25}, {321, 199, 14}, {421, 219, 10}, {327, 209, 8},
    {407, 155, 7}, {351, 171, 7}, {321, 187, 7}, {381, 215, 7}, {427, 223, 7}, {431, 225, 7},
};
static const blob_t P0_B[] = {   // 蓝
    {337, 31, 58}, {397, 75, 51}, {155, 447, 48}, {65, 387, 41}, {111, 425, 37}, {41, 355, 32}, {293, 65, 27},
    {281, 35, 13}, {103, 391, 13}, {313, 81, 12}, {197, 427, 11}, {189, 417, 11}, {71, 349, 11}, {425, 115, 10},
    {27, 329, 10}, {267, 65, 9}, {269, 71, 8}, {413, 121, 8}, {277, 45, 7}, {303, 87, 7}, {349, 87, 7}, {419, 119, 7},
    {405, 123, 7}, {139, 405, 7},
};
static const blob_t P1_A[] = {   // 红
    {337, 435, 62}, {399, 389, 54}, {127, 69, 34}, {155, 53, 33}, {91, 97, 33}, {65, 115, 25}, {181, 37, 24},
    {87, 283, 24}, {67, 289, 23}, {285, 407, 19}, {389, 339, 18}, {279, 423, 15}, {277, 443, 14}, {185, 59, 13},
    {95, 67, 13}, {445, 187, 13}, {405, 337, 13}, {45, 129, 13}, {443, 175, 13}, {57, 271, 11}, {121, 277, 11},
    {293, 393, 11}, {121, 101, 11}, {109, 285, 11}, {193, 19, 10}, {441, 165, 10}, {451, 197, 10}, {417, 341, 9},
    {267, 449, 9}, {43, 119, 9}, {51, 303, 9}, {61, 93, 8}, {81, 263, 8}, {65, 269, 8}, {163, 23, 7}, {129, 37, 7},
    {195, 55, 7}, {181, 69, 7}, {85, 127, 7}, {37, 137, 7}, {455, 203, 7}, {87, 261, 7}, {105, 271, 7}, {127, 271, 7},
    {107, 275, 7}, {129, 275, 7}, {425, 345, 7}, {349, 377, 7}, {301, 387, 7}, {267, 421, 7}, {251, 447, 7},
    {261, 451, 7},
};
static const blob_t P1_B[] = {   // 蓝
    {115, 427, 85}, {305, 61, 42}, {359, 93, 40}, {387, 117, 35}, {61, 365, 23}, {187, 387, 21}, {345, 59, 19},
    {79, 353, 17}, {273, 37, 16}, {267, 71, 16}, {417, 129, 14}, {321, 97, 13}, {283, 27, 13}, {93, 347, 13},
    {195, 445, 11}, {175, 371, 11}, {273, 83, 11}, {411, 139, 11}, {341, 43, 9}, {45, 349, 9}, {395, 85, 8},
    {325, 107, 8}, {357, 131, 8}, {103, 345, 8}, {195, 409, 8}, {203, 449, 8}, {293, 23, 7}, {337, 39, 7},
    {267, 49, 7}, {361, 55, 7}, {255, 65, 7}, {403, 145, 7}, {67, 345, 7}, {109, 345, 7}, {169, 365, 7},
    {183, 369, 7}, {195, 403, 7}, {197, 435, 7},
};

typedef struct {
    uint32_t bg, ca, cb, cc, rim;     // 底色、色块 A/B/C、A 和 C 的描边（0 = 不描边）
    const blob_t *a, *b, *c;
    int na, nb, nc;
    bool soft;                     // 色块边缘柔和（外面再套两圈半透明）
    uint32_t ring_off, ring_on;    // 外圈：底色、亮色（0 = 不随车速点亮）
    uint32_t bar, thumb;           // 横条、横条中间的滑块（0 = 没有滑块，横条中间一道缺口）
    uint32_t text;
    bool fuel_bar;                 // 百分数上方的小油量条
    int speed_cy, gear_cy, time_cy, unit_cy, pct_cy, bar_y, bar_x0, bar_x1;
} pal_t;

static const pal_t PAL[2] = {
    {0x4A2F50, 0xF2946A, 0x1816EC, 0xEC7A18, 0xC0302C, P0_A, P0_B, P0_C,
     sizeof P0_A / sizeof P0_A[0], sizeof P0_B / sizeof P0_B[0], sizeof P0_C / sizeof P0_C[0],
     false, 0xC8B4C8, 0, 0x9088B0, 0, 0xF6F4F8, false, 234, 96, 48, 318, 442, 145, 107, 364},
    {0x000000, 0x9C2632, 0x0418A8, 0, 0, P1_A, P1_B, NULL,
     sizeof P1_A / sizeof P1_A[0], sizeof P1_B / sizeof P1_B[0], 0,
     true, 0x585060, 0xB8D028, 0x262634, 0x1242A8, 0xD6D8DC, true, 237, 100, 52, 323, 440, 148, 72, 394},
};

enum { RING_R = 232, RING_W = 3, RING_A0 = 135, RING_SWEEP = 270, RING_MAX = 120 };

static int s_pal = CAR_CAMO_PAL;
static lv_obj_t *s_root, *s_speed, *s_gear, *s_time, *s_pct, *s_ring, *s_fuel, *s_thumb;
static DIAL_BSS ride_state_t s_last;
static bool s_have_last;

static lv_obj_t *text_c(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, t);
    return l;
}

// 字不许非等比压窄或拉宽，等比也只许 90%–110%
static void scale_text(lv_obj_t *l, int scale)
{
    lv_obj_set_style_transform_pivot_x(l, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(l, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(l, LV_CLAMP(231, scale, 281), 0);
}

static void blobs(lv_obj_t *p, const blob_t *b, int n, uint32_t c, bool soft, uint32_t rim)
{
    // 描边：先铺一层大 2 px 的描边色，再盖本色，色块外缘留下一圈细边
    if (rim)
        for (int i = 0; i < n; i++) uk_dot(p, b[i].r + 2, rim, LV_ALIGN_CENTER, b[i].x - UK_C, b[i].y - UK_C);
    if (soft) {
        // 柔边：每个圆外面先铺两圈半透明
        static const struct { int dr; lv_opa_t opa; } halo[] = {{16, LV_OPA_20}, {8, LV_OPA_40}};
        for (int h = 0; h < 2; h++)
            for (int i = 0; i < n; i++) {
                lv_obj_t *d = uk_dot(p, b[i].r + halo[h].dr, c, LV_ALIGN_CENTER, b[i].x - UK_C, b[i].y - UK_C);
                lv_obj_set_style_bg_opa(d, halo[h].opa, 0);
            }
    }
    for (int i = 0; i < n; i++) uk_dot(p, b[i].r, c, LV_ALIGN_CENTER, b[i].x - UK_C, b[i].y - UK_C);
}

static void build(lv_obj_t *p)
{
    const pal_t *P = &PAL[s_pal];
    s_root = p;
    uk_box(p, UK_W, UK_W, 0, P->bg, 0, LV_ALIGN_CENTER, 0, 0);
    blobs(p, P->a, P->na, P->ca, P->soft, P->rim);
    if (P->c) blobs(p, P->c, P->nc, P->cc, P->soft, P->rim);
    blobs(p, P->b, P->nb, P->cb, P->soft, 0);

    // 外圈细环：配色 1 按车速从左下点亮
    s_ring = uk_arc(p, RING_R, RING_W, P->ring_on ? RING_A0 : 0, P->ring_on ? RING_SWEEP : 360,
                    P->ring_off, P->ring_on ? P->ring_on : P->ring_off);
    lv_obj_set_style_arc_rounded(s_ring, false, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(s_ring, false, LV_PART_MAIN);

    s_time = text_c(p, &font_mb_28, P->text, 239, P->time_cy, "--:--");
    scale_text(s_time, 281);
    s_gear = text_c(p, &font_mb_77, P->text, 238, P->gear_cy, "--");

    // 横条：横向 G 值（has_g/g_lat，向右为正），±1 g 走到两端；没有数据时滑块（或缺口）停在中间
    int bw = P->bar_x1 - P->bar_x0;
    uk_box(p, bw, 8, 4, P->bar, 0, LV_ALIGN_TOP_LEFT, P->bar_x0, P->bar_y - 4);
    if (P->thumb) s_thumb = uk_box(p, 28, 12, 6, P->thumb, 0, LV_ALIGN_CENTER, (P->bar_x0 + P->bar_x1) / 2 - UK_C, P->bar_y - UK_C);
    else s_thumb = uk_box(p, 3, 8, 0, P->bg, 0, LV_ALIGN_CENTER, (P->bar_x0 + P->bar_x1) / 2 + 1 - UK_C, P->bar_y - UK_C);

    s_speed = text_c(p, &font_mb_155, P->text, 231, P->speed_cy, "--");
    lv_obj_t *u = text_c(p, &font_cn_20, P->text, 226, P->unit_cy, "km/h");
    lv_obj_set_style_text_letter_space(u, 1, 0);

    if (P->fuel_bar) {
        uk_box(p, 47, 7, 3, 0x1E1E31, 0, LV_ALIGN_TOP_LEFT, 204, 400);
        s_fuel = uk_box(p, 17, 7, 3, 0x37D434, 0, LV_ALIGN_TOP_LEFT, 204, 400);
    } else {
        s_fuel = NULL;
    }
    s_pct = uk_numunit(p, &font_cn_24, &font_cn_14, P->text, P->text, LV_ALIGN_CENTER, 223 - UK_C, P->pct_cy - UK_C);
    lv_obj_set_style_pad_column(s_pct, 6, 0);
    scale_text(lv_obj_get_child(s_pct, 0), 281);
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    const pal_t *P = &PAL[s_pal];
    s_last = *s;
    s_have_last = true;
    bool ok = uk_speed_ok(s);
    int v = ok ? uk_speed(s) : 0;
    uk_text(s_speed, ok ? "%d" : "--", v);
    int travel = (P->bar_x1 - P->bar_x0) / 2 - (P->thumb ? 14 : 2);
    int gx = s->has_g ? (int)lroundf(LV_CLAMP(-1.0f, s->g_lat, 1.0f) * travel) : 0;
    lv_obj_align(s_thumb, LV_ALIGN_CENTER, (P->bar_x0 + P->bar_x1) / 2 - UK_C + (P->thumb ? 0 : 1) + gx, P->bar_y - UK_C);
    if (P->ring_on) uk_arc_set(s_ring, LV_CLAMP(0, v, RING_MAX) * 1000 / RING_MAX);
    else uk_arc_set(s_ring, 0);

    struct tm t;
    if (sys_clock(&t)) uk_text(s_time, "%02d:%02d", t.tm_hour, t.tm_min);
    else uk_text(s_time, "--:--");

    if (s->obd_connected && s->has_fuel) {
        char num[12];
        snprintf(num, sizeof num, "%d", LV_CLAMP(0, s->fuel_pct, 100));
        uk_numunit_set(s_pct, num, "%");
        if (s_fuel) {
            uk_show(s_fuel, s->fuel_pct > 0);
            lv_obj_set_width(s_fuel, LV_MAX(7, 47 * LV_CLAMP(0, s->fuel_pct, 100) / 100));
        }
    } else {
        uk_numunit_set(s_pct, "--", "%");
        if (s_fuel) uk_show(s_fuel, false);
    }
}

static void create(lv_obj_t *p)
{
    build(p);
}

static void tap(int x, int y)
{
    (void)x;
    (void)y;
    s_pal ^= 1;
    lv_obj_t *p = s_root;
    lv_obj_clean(p);
    build(p);
    if (s_have_last) update(&s_last);
}

const dial_t dial_car_camo = {"camo", create, update, NULL, tap, DIAL_MAIN, &s_pal, 2};
