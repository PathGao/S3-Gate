// 汽车 · 透视道路：地平线上方天空、落日、楼群，左上转速圆盘、右上大号车速；
// 下方透视道路（左右边线、中线虚线、路桩）、网格地面、右侧水面，路中央是本车箭头；
// 底部三条读数条（水温、转速、油量）和「实时 + 电压」胶囊。
// 两套皮肤，点一下屏幕切换：0 = 霓虹，1 = 粉色。
// 顶部不画标题胶囊和翻页点；粉色版的棕榈树是插画，需要底图，不做。
// 道路「往前跑」是动画，规定不加，静止画。
#include <math.h>
#include <stdio.h>
#include "uk.h"
#include "app.h"

#ifndef CAR_ROAD_PAL
#define CAR_ROAD_PAL 0
#endif

enum { HORIZON = 154, SKY_N = 8, SUN_N = 6, BLD_N = 6, GRID_N = 8, RAY_N = 7 };

typedef struct {
    uint32_t bg;
    struct { int16_t y; uint32_t c; } sky[SKY_N];   // 天空色标，y 递增，c = 0 结束
    struct { int16_t y0, y1; uint32_t c0, c1; } sun[SUN_N];   // 落日横条（只画圆内部分）
    uint32_t bld, horizon;
    uint32_t floor_top, floor_bot, grid, road, road_l, road_r, dash, marker;
    uint32_t water, water_edge, water_line;
    bool rim_arcs;                       // 右侧边缘两段粉弧（霓虹版才有）
    // 左上圆盘
    int gx, gy, gr;
    uint32_t g_fill, g_ring, g_arc, g_txt;
    bool gear;                           // 圆盘里有档位（粉色版）
    uint32_t speed, speed_ol, kmh;     // speed_ol：车速浅色描边（0 = 没有）
    uint32_t panel, panel_border, txt;
    uint32_t bar_on[3], bar_off[3];
    uint32_t nav_ring, nav_arrow, nav_fill;
    uint32_t live_dot, batt, batt_dim;   // batt_dim：电池里没电的那段
} pal_t;

static const pal_t PAL[2] = {
    {   // 霓虹
        .bg = 0x030305,
        .sky = {{98, 0x0E0090}, {128, 0x16009A}, {146, 0x3300AA}, {152, 0x7000B3}},
        .sun = {{125, 137, 0xF965EF, 0xF880C1}, {140, 145, 0xFFA2B6, 0xFFCCB7}, {148, 154, 0xFFB395, 0xFFD193}},
        .bld = 0xC200C0, .horizon = 0xFF60F8,
        .floor_top = 0x0A0230, .floor_bot = 0x030305, .grid = 0x140C7A, .road = 0x030328,
        .road_l = 0xFB70E0, .road_r = 0x50E0F0, .dash = 0xF6F27E, .marker = 0xFF6A1E,
        .water = 0x0416C4, .water_edge = 0x30E8F0, .water_line = 0x1530D6, .rim_arcs = true,
        .gx = 114, .gy = 114, .gr = 40, .g_fill = 0x040319, .g_ring = 0x5E24A5, .g_arc = 0, .g_txt = 0xFFFFFF,
        .gear = false, .speed = 0x9AFFD6, .kmh = 0xFFFFFF,
        .panel = 0x04030F, .panel_border = 0x2E4A66, .txt = 0xFFFFFF,
        .bar_on = {0x36FFA8, 0x36F9FD, 0xEED944}, .bar_off = {0x157A34, 0x0A46C0, 0x7C2613},
        .nav_ring = 0xFFFFFF, .nav_arrow = 0x31FFFA, .nav_fill = 0x040122,
        .live_dot = 0x4EFF99, .batt = 0x4EFF99, .batt_dim = 0x123A2A,
    },
    {   // 粉色
        .bg = 0x0293AA,
        .sky = {{0, 0x0293AA}, {50, 0x03BCD2}, {88, 0x09D8EC}, {112, 0x29E7BB}, {124, 0x78E489}, {136, 0xD5D665},
                {148, 0xF5D256}, {152, 0xF5C050}},
        .sun = {{125, 137, 0xE83A48, 0xE86035}, {137, 140, 0xFFA966, 0xFFA966}, {140, 146, 0xE37F29, 0xDD741A},
                {146, 150, 0xFFB64A, 0xFFB448}, {150, 154, 0xF49034, 0xF5793D}},
        .bld = 0x9CC8A0, .horizon = 0xE03A40,
        .floor_top = 0xF4C4D4, .floor_bot = 0xF3C0CE, .grid = 0xDEA8B9, .road = 0x203161,
        .road_l = 0xC3415F, .road_r = 0x2B1E3B, .dash = 0xEEE8FF, .marker = 0x2A4A5A,
        .water = 0x02D3DC, .water_edge = 0xCEFDFF, .water_line = 0x02D3DC, .rim_arcs = false,
        .gx = 107, .gy = 104, .gr = 47, .g_fill = 0xF1E1F3, .g_ring = 0, .g_arc = 0xD91644, .g_txt = 0x2A2238,
        .gear = true, .speed = 0x156B6E, .speed_ol = 0xCFF3EA, .kmh = 0x2A2020,
        .panel = 0x2D2C3E, .panel_border = 0x3A3848, .txt = 0xFFFFFF,
        .bar_on = {0x2EC050, 0x2A7CF0, 0xF08A30}, .bar_off = {0x1E5A2A, 0x1B3258, 0x4E3C36},
        .nav_ring = 0xFFFFFF, .nav_arrow = 0xF40830, .nav_fill = 0x203161,
        .live_dot = 0x3BE060, .batt = 0x3BE060, .batt_dim = 0x2A4A3A,
    },
};

// 楼群（霓虹版量的位置，粉色版同位置换色）：左、右、顶边
static const int16_t BLD[BLD_N][3] = {{38, 51, 130}, {62, 69, 119}, {69, 76, 133}, {150, 164, 128}, {387, 403, 129}, {414, 424, 114}};
// 地面横线到地平线的距离（越往下越疏）
static const int16_t GRID_DY[GRID_N] = {4, 8, 13, 21, 34, 54, 86, 138};
// 路线：x = x0 + k (y - 154)
#define ROAD_L(y) (211.5f - 0.168f * ((y) - HORIZON))
#define ROAD_R(y) (226.0f + 0.251f * ((y) - HORIZON))
#define WATER(y)  (337.0f + 0.182f * ((y) - HORIZON))
#define CENTER(y) (219.0f + 0.0417f * ((y) - 160))
// 中线虚线（y 段）、路桩（x, 上, 下）
static const int16_t DASH[][2] = {{174, 179}, {189, 199}, {218, 235}, {268, 287}, {358, 403}};
static const int16_t MARK[][3] = {{188, 241, 257}, {255, 243, 251}, {172, 325, 348}, {280, 326, 349}};

// 读数条：左端、长度、中心 y、数值中心 x
// 车速：左对齐，数字左边 244、底边 149（label 框比字形大，偏移按实际渲染调）
enum { SPEED_X = 240, SPEED_Y = 100 };
enum { BAR_Y = 356, BAR_H = 7, BAR_LEN = 72, VAL_Y = 381 };
static const int BAR_X[3] = {113, 199, 284}, VAL_X[3] = {151, 233, 318};

static int s_pal = CAR_ROAD_PAL;
// 胶囊里的电池：18×15，公共画法的极柱高 3、线宽 2，外壳内框 14×8（x 2..15、y 5..12）
#define BATT_X  246
#define BATT_Y  412
#define BATT_W  18
#define BATT_H  15
#define BATT_T  2
#define BATT_IY 5
#define BATT_IW 14
#define BATT_IH 8
static lv_obj_t *s_root, *s_speed, *s_speed_ol[4], *s_sdash[3], *s_grpm, *s_gear, *s_fill[3], *s_val[3], *s_volt, *s_batt, *s_btrack, *s_bfill;
static DIAL_BSS ride_state_t s_last;

static uint32_t mix(uint32_t a, uint32_t b, int t, int n)
{
    int r = (int)((a >> 16) & 0xFF) + ((int)((b >> 16) & 0xFF) - (int)((a >> 16) & 0xFF)) * t / n;
    int g = (int)((a >> 8) & 0xFF) + ((int)((b >> 8) & 0xFF) - (int)((a >> 8) & 0xFF)) * t / n;
    int bl = (int)(a & 0xFF) + ((int)(b & 0xFF) - (int)(a & 0xFF)) * t / n;
    return (uint32_t)(r << 16 | g << 8 | bl);
}

static void rect(lv_layer_t *L, int x0, int y0, int x1, int y1, uint32_t c)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(c);
    lv_area_t a = {x0, y0, x1, y1};
    lv_draw_rect(L, &d, &a);
}

// 竖向渐变块
static void vgrad(lv_layer_t *L, int x0, int y0, int x1, int y1, uint32_t c0, uint32_t c1)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(c0);
    d.bg_grad.dir = LV_GRAD_DIR_VER;
    d.bg_grad.stops_count = 2;
    d.bg_grad.stops[0].color = lv_color_hex(c0);
    d.bg_grad.stops[0].opa = LV_OPA_COVER;
    d.bg_grad.stops[0].frac = 0;
    d.bg_grad.stops[1].color = lv_color_hex(c1);
    d.bg_grad.stops[1].opa = LV_OPA_COVER;
    d.bg_grad.stops[1].frac = 255;
    lv_area_t a = {x0, y0, x1, y1};
    lv_draw_rect(L, &d, &a);
}

static void line(lv_layer_t *L, float x0, float y0, float x1, float y1, int w, uint32_t c)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = lv_color_hex(c);
    d.width = w;
    d.p1.x = x0; d.p1.y = y0; d.p2.x = x1; d.p2.y = y1;
    lv_draw_line(L, &d);
}

static void tri(lv_layer_t *L, float ax, float ay, float bx, float by, float cx, float cy, uint32_t c)
{
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color = lv_color_hex(c);
    d.p[0].x = ax; d.p[0].y = ay; d.p[1].x = bx; d.p[1].y = by; d.p[2].x = cx; d.p[2].y = cy;
    lv_draw_triangle(L, &d);
}

// 四边形（两个三角）
static void quad(lv_layer_t *L, float ax, float ay, float bx, float by, float cx, float cy, float dx, float dy, uint32_t c)
{
    tri(L, ax, ay, bx, by, cx, cy, c);
    tri(L, ax, ay, cx, cy, dx, dy, c);
}

// 整个景：天空、落日、楼、地面、网格、水面、道路
static void scene_draw(lv_event_t *e)
{
    lv_layer_t *L = lv_event_get_layer(e);
    const pal_t *P = &PAL[s_pal];
    const int B = UK_W - 1;

    rect(L, 0, 0, B, B, P->bg);
    for (int i = 0; i + 1 < SKY_N && P->sky[i + 1].c; i++)
        vgrad(L, 0, P->sky[i].y, B, P->sky[i + 1].y - 1, P->sky[i].c, P->sky[i + 1].c);
    rect(L, 0, P->sky[SKY_N - 1].c ? P->sky[SKY_N - 1].y : 152, B, HORIZON, PAL[s_pal].sky[0].c ? P->horizon : P->horizon);

    // 楼
    for (int i = 0; i < BLD_N; i++) rect(L, BLD[i][0], BLD[i][2], BLD[i][1], HORIZON - 1, P->bld);
    // 落日：圆心 (195, 153)、半径 28，一条条横着画，每行只画圆内那段
    for (int i = 0; i < SUN_N && P->sun[i].y1; i++) {
        for (int y = P->sun[i].y0; y < P->sun[i].y1; y++) {
            float dy = 153.0f - y;
            if (dy < 0 || dy > 28) continue;
            int hw = (int)lroundf(sqrtf(28.0f * 28.0f - dy * dy));
            rect(L, 195 - hw, y, 195 + hw, y,
                 mix(P->sun[i].c0, P->sun[i].c1, y - P->sun[i].y0, LV_MAX(1, P->sun[i].y1 - 1 - P->sun[i].y0)));
        }
    }

    // 地面：近地平线处带一点颜色，往下变成底色
    vgrad(L, 0, HORIZON, B, 250, P->floor_top, P->floor_bot);
    rect(L, 0, 251, B, B, P->floor_bot);
    // 网格：横线 + 从灭点散开的射线
    for (int i = 0; i < GRID_N; i++) rect(L, 0, HORIZON + GRID_DY[i], B, HORIZON + GRID_DY[i] + 1, P->grid);
    for (int i = 0; i < RAY_N; i++) {
        float xb = 219.0f + (i - 3) * 150.0f + (i >= 3 ? 150.0f : 0.0f);
        line(L, 219.0f, HORIZON, xb, (float)B, 2, P->grid);
    }
    // 水面：边线右边整块
    quad(L, WATER(HORIZON), HORIZON, (float)UK_W, HORIZON, (float)UK_W, (float)UK_W, WATER(UK_W), (float)UK_W, P->water);
    for (int i = 3; i < GRID_N; i++) rect(L, (int)WATER(HORIZON + GRID_DY[i]), HORIZON + GRID_DY[i], B,
                                          HORIZON + GRID_DY[i] + 1, P->water_line);
    line(L, WATER(HORIZON), HORIZON, WATER(UK_W), UK_W, 4, P->water_edge);
    // 路面和两条边线
    quad(L, ROAD_L(HORIZON), HORIZON, ROAD_R(HORIZON), HORIZON, ROAD_R(UK_W), UK_W, ROAD_L(UK_W), UK_W, P->road);
    line(L, ROAD_L(HORIZON), HORIZON, ROAD_L(UK_W), UK_W, 4, P->road_l);
    line(L, ROAD_R(HORIZON), HORIZON, ROAD_R(UK_W), UK_W, 4, P->road_r);
    // 中线虚线、路桩
    for (unsigned i = 0; i < sizeof DASH / sizeof DASH[0]; i++) {
        int w = DASH[i][0] < 250 ? 3 : 4;
        line(L, CENTER(DASH[i][0]), DASH[i][0], CENTER(DASH[i][1]), DASH[i][1], w, P->dash);
    }
    for (unsigned i = 0; i < sizeof MARK / sizeof MARK[0]; i++)
        rect(L, MARK[i][0] - 1, MARK[i][1], MARK[i][0] + 2, MARK[i][2], P->marker);
    // 地平线
    rect(L, 0, HORIZON - 2, B, HORIZON, P->horizon);

    // 右侧边缘两段粉弧
    if (P->rim_arcs) {
        lv_draw_arc_dsc_t a;
        lv_draw_arc_dsc_init(&a);
        a.color = lv_color_hex(0xF050E8);
        a.center.x = UK_C; a.center.y = UK_C;
        a.radius = 224; a.width = 3;
        a.start_angle = 323; a.end_angle = 340;
        lv_draw_arc(L, &a);
        a.start_angle = 23; a.end_angle = 40;
        lv_draw_arc(L, &a);
    }
}

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, t);
    return l;
}

// 等比缩放只许 90%–110%
static void scale_text(lv_obj_t *l, int scale)
{
    lv_obj_set_style_transform_pivot_x(l, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(l, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(l, LV_CLAMP(231, scale, 281), 0);
}

static lv_obj_t *box(lv_obj_t *p, int x, int y, int w, int h, int r, uint32_t c)
{
    return uk_box(p, w, h, r, c, 0, LV_ALIGN_TOP_LEFT, x, y);
}

// 本车箭头：白圈里一个箭头
static void nav_draw(lv_event_t *e)
{
    lv_layer_t *L = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    float cx = (a.x1 + a.x2 + 1) / 2.0f, cy = (a.y1 + a.y2 + 1) / 2.0f;
    uint32_t c = PAL[s_pal].nav_arrow;
    tri(L, cx, cy - 11, cx - 9, cy + 10, cx, cy + 5, c);
    tri(L, cx, cy - 11, cx, cy + 5, cx + 9, cy + 10, c);
}

static void build(lv_obj_t *p)
{
    const pal_t *P = &PAL[s_pal];
    s_root = p;
    lv_obj_t *sc = lv_obj_create(p);
    lv_obj_remove_style_all(sc);
    lv_obj_remove_flag(sc, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(sc, UK_W, UK_W);
    lv_obj_center(sc);
    lv_obj_add_event_cb(sc, scene_draw, LV_EVENT_DRAW_MAIN, NULL);

    // 左上圆盘
    lv_obj_t *g = uk_box(p, 2 * P->gr, 2 * P->gr, LV_RADIUS_CIRCLE, P->g_fill, 0, LV_ALIGN_TOP_LEFT, P->gx - P->gr,
                         P->gy - P->gr);
    if (P->g_ring) {
        lv_obj_set_style_border_color(g, lv_color_hex(P->g_ring), 0);
        lv_obj_set_style_border_width(g, 5, 0);
    }
    if (P->g_arc) {
        lv_obj_t *a = uk_arc(p, P->gr - 5, 5, 125, 110, P->g_arc, P->g_arc);
        lv_obj_align(a, LV_ALIGN_CENTER, P->gx - UK_C, P->gy - UK_C);
    }
    s_gear = NULL;
    if (P->gear) {
        s_gear = text_at(p, &font_mb_28, P->g_txt, 109, 97, "--");
        s_grpm = text_at(p, &font_mb_20, P->g_txt, 108, 129, "--");
        scale_text(s_grpm, 231);
    } else {
        s_grpm = text_at(p, &font_mb_20, P->g_txt, 113, 130, "--");
        scale_text(s_grpm, 238);
    }

    // 车速（左对齐，左边 244、底边 150）和 KM/H
    // 粉色版数字外有一圈浅色描边：上下左右各偏 2 px 的四份浅色字垫底
    static const int8_t OL[4][2] = {{-2, 0}, {2, 0}, {0, -2}, {0, 2}};
    for (int i = 0; i < 4; i++) {
        s_speed_ol[i] = NULL;
        if (!P->speed_ol) continue;
        s_speed_ol[i] = uk_label(p, &font_mb_70, P->speed_ol, LV_ALIGN_TOP_LEFT, SPEED_X + OL[i][0], SPEED_Y + OL[i][1]);
        lv_obj_set_style_text_align(s_speed_ol[i], LV_TEXT_ALIGN_LEFT, 0);
    }
    s_speed = uk_label(p, &font_mb_70, P->speed, LV_ALIGN_TOP_LEFT, SPEED_X, SPEED_Y);
    lv_obj_set_style_text_align(s_speed, LV_TEXT_ALIGN_LEFT, 0);
    // 70 号字没有「-」：没车速时在三位数的位置画三条横杠
    for (int i = 0; i < 3; i++) s_sdash[i] = box(p, 253 + 46 * i, 122, 22, 8, 2, P->speed);
    lv_obj_t *kmh = uk_label(p, &font_mb_20, P->kmh, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_label_set_text(kmh, "KM/H");
    lv_obj_align(kmh, LV_ALIGN_TOP_LEFT, 386, 137);
    scale_text(kmh, 231);

    // 本车箭头
    lv_obj_t *nav = uk_box(p, 42, 42, LV_RADIUS_CIRCLE, P->nav_fill, 0, LV_ALIGN_TOP_LEFT, 232 - 21, 296 - 21);
    lv_obj_set_style_border_color(nav, lv_color_hex(P->nav_ring), 0);
    lv_obj_set_style_border_width(nav, 3, 0);
    lv_obj_add_event_cb(nav, nav_draw, LV_EVENT_DRAW_MAIN_END, NULL);

    // 读数面板
    lv_obj_t *pn = box(p, 100, 347, 270, 47, 12, P->panel);
    lv_obj_set_style_border_color(pn, lv_color_hex(P->panel_border), 0);
    lv_obj_set_style_border_width(pn, 2, 0);
    for (int i = 0; i < 3; i++) {
        box(p, BAR_X[i], BAR_Y - BAR_H / 2, BAR_LEN, BAR_H, BAR_H / 2, P->bar_off[i]);
        s_fill[i] = box(p, BAR_X[i], BAR_Y - BAR_H / 2, BAR_H, BAR_H, BAR_H / 2, P->bar_on[i]);
        s_val[i] = text_at(p, &font_mb_20, P->txt, VAL_X[i], VAL_Y, "--");
        scale_text(s_val[i], 238);
    }
    // 中线虚线压在面板上面
    if (!s_pal) {
        lv_obj_t *d = box(p, 226, 358, 4, 12, 0, P->dash);
        (void)d;
    }

    // 「实时 | 电压」胶囊：胶囊和整组墨迹（电压按「14.1V」）都以 x=233 居中，各项中线都在 y=419.5
    lv_obj_t *pill = box(p, 126, 402, 214, 36, 18, P->panel);
    lv_obj_set_style_border_color(pill, lv_color_hex(P->panel_border), 0);
    lv_obj_set_style_border_width(pill, 2, 0);
    uk_dot(p, 4, P->live_dot, LV_ALIGN_TOP_LEFT, 145, 416);
    scale_text(text_at(p, &font_cnb_20, P->txt, 190, 420, "实时"), 231);
    box(p, 234, 410, 1, 20, 0, P->panel_border);
    // 汽车蓄电池：外壳用公共画法（不画它自己的填充），电量条在本表盘画，铺满外壳内框不留缝，
    // 没电的那段画暗绿，空/满的分界一眼能看出来。没接 OBD 时只有空壳
    s_batt = uk_batt(p, UK_BATT_LINE | UK_BATT_POSTS, BATT_W, BATT_H, P->batt, UK_BATT_NO_DIM);
    lv_obj_align(s_batt, LV_ALIGN_TOP_LEFT, BATT_X, BATT_Y);
    s_btrack = box(p, BATT_X + BATT_T, BATT_Y + BATT_IY, BATT_IW, BATT_IH, 1, P->batt_dim);
    s_bfill = box(p, BATT_X + BATT_T, BATT_Y + BATT_IY, BATT_IW, BATT_IH, 1, P->batt);
    s_volt = text_at(p, &font_mb_20, P->txt, 303, 420, "--");
    lv_obj_set_width(s_volt, 64);   // 定宽左对齐：「--」也贴着电池，不飘到右边
    lv_obj_set_style_text_align(s_volt, LV_TEXT_ALIGN_LEFT, 0);
    scale_text(s_volt, 274);
}

static void update(const ride_state_t *s)
{
    uk_batt_set(s_batt, -1);
    // OBD 各项按自己的 has_ 标志显示：车不支持的那项「--」，读数条不走
    bool obd = s->obd_connected;
    bool has_rpm = obd && s->has_rpm, has_cool = obd && s->has_coolant, has_bv = obd && s->has_batt_v;
    int bp = uk_batt_pct_12v(has_bv, s->batt_v);
    uk_show(s_btrack, bp >= 0);
    uk_show(s_bfill, bp > 0);
    if (bp > 0) lv_obj_set_width(s_bfill, LV_MAX(2, (BATT_IW * bp + 50) / 100));
    s_last = *s;
    bool ok = uk_speed_ok(s);
    int v0 = LV_CLAMP(0, uk_speed(s), 999);
    uk_text(s_speed, ok ? "%03d" : "", v0);
    for (int i = 0; i < 4; i++)
        if (s_speed_ol[i]) uk_text(s_speed_ol[i], ok ? "%03d" : "", v0);
    for (int i = 0; i < 3; i++) uk_show(s_sdash[i], !ok);
    char rpm[12];
    if (has_rpm) snprintf(rpm, sizeof rpm, "%d.%dK", LV_CLAMP(0, s->rpm, 9999) / 1000, LV_CLAMP(0, s->rpm, 9999) / 100 % 10);
    else snprintf(rpm, sizeof rpm, "--");
    uk_text(s_grpm, "%s", rpm);
    if (s_gear) {
        if (s->gear) uk_text(s_gear, "%c", s->gear);
        else uk_text(s_gear, "--");
    }

    // 读数条：水温 0–130 °C、转速 0–8000、油量 %
    int v[3] = {has_cool ? LV_CLAMP(0, s->coolant_c, 130) * 1000 / 130 : 0, has_rpm ? LV_CLAMP(0, s->rpm, 8000) / 8 : 0,
                obd && s->has_fuel ? LV_CLAMP(0, s->fuel_pct, 100) * 10 : 0};
    for (int i = 0; i < 3; i++) lv_obj_set_width(s_fill[i], LV_MAX(BAR_H, BAR_LEN * v[i] / 1000));
    if (has_cool) uk_text(s_val[0], "%d°", s->coolant_c);
    else uk_text(s_val[0], "--");
    uk_text(s_val[1], "%s", rpm);
    if (obd && s->has_fuel) uk_text(s_val[2], "%d%%", LV_CLAMP(0, s->fuel_pct, 100));
    else uk_text(s_val[2], "--");
    if (has_bv) uk_text(s_volt, "%.1fV", (double)s->batt_v);
    else uk_text(s_volt, "--");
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
    update(&s_last);
}

const dial_t dial_car_road = {"road", create, update, NULL, tap, DIAL_MAIN, &s_pal, 2};
