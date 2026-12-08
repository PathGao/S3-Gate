// 汽车 · 方位刻度时钟：黑底，整圈青色发光环，一段指向导航目标的红弧；12 根方位短刻度和 W/E/S 字母，
// 北方是红色三角加红色 N；中间大字时间（时、分中间空一格）。
// 航向：手机导航发来位置（pos_ok）时刻度圈、字母、指北标按 pos_hdg 转（车头朝上，北在 270° − 航向）；
// 没有航向时固定在默认角度（HDG_DEG）。
// 红弧：导航时指向下一个路口（没有路口就指向目的地）相对车头的方位，亮红 0xF0585F。
// 方位用现有数据算（nav_target_rel）：手机路线（地图 type 2）+ 当前位置和航向（#p）+ 到下个路口的距离（nav_dist_m）。
// 不在导航、没有位置或路线、坐标系对不上时不画。
#include <math.h>
#include "uk.h"
#include "app.h"
#include "sys.h"

#define C_BG      0x000000
#define C_TIME    0xFCFAFF
#define C_LETTER  0xB8AED6
#define C_TICK    0xA8A7B4
#define C_RED     0xF0585F     // 红弧（亮红）
#define C_NRED    0xE82562     // 指北三角
#define C_NTXT    0xC80D47     // 红色 N
#define C_RING    0x7CF0FF     // 青环亮芯
#define C_GLOW    0x1C78A6     // 青环内侧光带
#define C_HALO    0x0A3A58     // 青环最内侧暗光晕

enum {
    HDG_DEG = 18,              // 刻度圈相对屏幕的转角（默认），0 = 北朝上
    TICK_R0 = 158, TICK_R1 = 172, TICK_W = 5,
    N_TIP = 178, N_BASE = 152, N_HALF = 9,
    RED_R = 162, RED_W = 8, RED_HALF = 27,   // 红弧半长 27°
    HH_X = 191, MM_X = 292, TIME_Y = 234,
};

static lv_obj_t *s_hh, *s_mm, *s_face;
static int s_rot = HDG_DEG;   // 刻度圈的转角：北在 270° + s_rot（LVGL 角度）
static int s_red = -1000;     // 红弧中心相对车头的角度（度，顺时针为正，0 = 正前方）；-1000 = 不画

// 方位字母：转角为 HDG_DEG 时各字母中心离圆心的距离和角度，转角变了整体跟着转
static lv_obj_t *s_letter[4];
static const struct { const char *t; int r; float a; uint32_t c; } LETTER[4] = {
    {"N", 140, 289.6f, C_NTXT}, {"E", 127, 18.3f, C_LETTER}, {"S", 135, 106.8f, C_LETTER}, {"W", 125, 199.2f, C_LETTER},
};

static lv_obj_t *label_at(lv_obj_t *p, const lv_font_t *font, uint32_t color, int x, int y, const char *text)
{
    lv_obj_t *l = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, text);
    return l;
}

static void arc(lv_layer_t *layer, float cx, float cy, int r, int w, int a0, int a1, uint32_t c)
{
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.color = lv_color_hex(c);
    d.center = (lv_point_t){(int)cx, (int)cy};
    d.radius = r;
    d.width = w;
    d.start_angle = (a0 + 360) % 360;
    d.end_angle = (a1 + 360) % 360;
    lv_draw_arc(layer, &d);
}

static float rad(float deg) { return deg * 3.14159265f / 180.0f; }

static void draw_face(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    float cx = a.x1 + UK_C, cy = a.y1 + UK_C;

    // 青色发光环：最内侧暗光晕 + 内侧光带 + 外沿亮芯，做成完整一圈。
    // 分两个半圈画，免得起止角相同被当成空弧。
    for (int h = 0; h < 360; h += 180) {
        arc(layer, cx, cy, 233, 24, h, h + 180, C_HALO);
        arc(layer, cx, cy, 226, 12, h, h + 180, C_GLOW);
        arc(layer, cx, cy, 233, 5, h, h + 180, C_RING);
    }

    // 红弧：指向下一个路口 / 目的地（见文件头）。正前方在 LVGL 270°
    if (s_red != -1000) arc(layer, cx, cy, RED_R + RED_W / 2, RED_W, 270 + s_red - RED_HALF, 270 + s_red + RED_HALF, C_RED);

    // 12 根方位刻度（北方那根换成红三角）
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.width = TICK_W;
    d.color = lv_color_hex(C_TICK);
    for (int i = 0; i < 12; i++) {
        if (i == 9) continue;   // 270° + 转角 = 北
        float t = rad(s_rot + i * 30);
        d.p1 = (lv_point_precise_t){cx + TICK_R0 * cosf(t), cy + TICK_R0 * sinf(t)};
        d.p2 = (lv_point_precise_t){cx + TICK_R1 * cosf(t), cy + TICK_R1 * sinf(t)};
        lv_draw_line(layer, &d);
    }

    // 指北红三角：尖朝外
    float t = rad(272 + s_rot), ux = cosf(t), uy = sinf(t);   // 三角比刻度位置偏 2°
    lv_draw_triangle_dsc_t tr;
    lv_draw_triangle_dsc_init(&tr);
    tr.color = lv_color_hex(C_NRED);
    tr.p[0] = (lv_point_precise_t){cx + N_TIP * ux, cy + N_TIP * uy};
    tr.p[1] = (lv_point_precise_t){cx + N_BASE * ux - N_HALF * uy, cy + N_BASE * uy + N_HALF * ux};
    tr.p[2] = (lv_point_precise_t){cx + N_BASE * ux + N_HALF * uy, cy + N_BASE * uy - N_HALF * ux};
    lv_draw_triangle(layer, &tr);
}

// 方位字母：默认位置按当前转角转过去
static void place_letters(void)
{
    for (int i = 0; i < 4; i++) {
        float t = rad(LETTER[i].a + s_rot - HDG_DEG);
        lv_obj_align(s_letter[i], LV_ALIGN_CENTER, (int)lroundf(LETTER[i].r * cosf(t)),
                     (int)lroundf(LETTER[i].r * sinf(t)));
    }
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_CENTER, 0, 0);
    s_face = lv_obj_create(p);
    lv_obj_remove_style_all(s_face);
    lv_obj_set_size(s_face, UK_W, UK_W);
    lv_obj_set_pos(s_face, 0, 0);
    lv_obj_add_event_cb(s_face, draw_face, LV_EVENT_DRAW_MAIN, NULL);

    s_rot = HDG_DEG;
    s_red = -1000;
    for (int i = 0; i < 4; i++) s_letter[i] = label_at(p, &font_cnb_24, LETTER[i].c, UK_C, UK_C, LETTER[i].t);
    place_letters();

    // 时间：DejaVu Sans 73，数字高 54，「1」带底横
    s_hh = label_at(p, &font_dj_73, C_TIME, HH_X, TIME_Y, "--");
    s_mm = label_at(p, &font_dj_73, C_TIME, MM_X, TIME_Y, "--");
}


// 导航目标相对车头的角度（度，顺时针为正，−180..180）。算不出来返回 false。
// 平面坐标 y 朝北、航向北 0 顺时针（协议 2.15）。在路线上找离当前位置最近的点，
// 顺着路线往前走 nav_dist_m 米就是下一个路口；没有距离、已到达或走过了终点，就用终点（目的地）。
static bool nav_target_rel(const ride_state_t *s, float *rel)
{
    if (!s->nav_active || !s->pos_ok) return false;
    bool ok = false;
    const mn_map_t *mp = ride_map_lock();
    const mn_route_t *rt = mp && mp->have_route ? &mp->route : NULL;
    if (rt && rt->frame == s->pos_frame && rt->n >= 2) {
        // 最近的点
        int32_t x = rt->x0, y = rt->y0;
        int best = 0;
        float bd = INFINITY;
        for (int i = 0; i < rt->n; i++) {
            if (i) motonav_route_step(rt, i, &x, &y);
            float dx = x - s->pos_x, dy = y - s->pos_y, d = dx * dx + dy * dy;
            if (d < bd) bd = d, best = i;
        }
        // 从最近点往前走 nav_dist_m
        bool to_end = s->nav_dir == 'A' || s->nav_dist_m <= 0;
        float left = to_end ? INFINITY : (float)s->nav_dist_m;
        x = rt->x0, y = rt->y0;
        for (int i = 1; i <= best; i++) motonav_route_step(rt, i, &x, &y);
        float tx = x, ty = y;
        for (int i = best + 1; i < rt->n && left > 0; i++) {
            int32_t nx = x, ny = y;
            motonav_route_step(rt, i, &nx, &ny);
            float seg = hypotf((float)(nx - x), (float)(ny - y));
            if (seg >= left) {
                tx = x + (nx - x) * left / seg;
                ty = y + (ny - y) * left / seg;
                left = 0;
            } else {
                left -= seg;
                tx = nx, ty = ny;
            }
            x = nx, y = ny;
        }
        float dx = tx - s->pos_x, dy = ty - s->pos_y;
        if (dx * dx + dy * dy >= 1.0f) {
            float a = atan2f(dx, dy) * 180.0f / 3.14159265f - (float)(((s->pos_hdg % 360) + 360) % 360);
            *rel = fmodf(a + 540.0f, 360.0f) - 180.0f;
            ok = true;
        }
    }
    ride_map_unlock();
    return ok;
}

static void update(const ride_state_t *s)
{
    // 刻度圈转角：北在屏幕上的角度 = 270° − 航向
    int rot = s->pos_ok ? -(((s->pos_hdg % 360) + 360) % 360) : HDG_DEG;
    if (rot != s_rot) {
        s_rot = rot;
        place_letters();
        lv_obj_invalidate(s_face);
    }
    float rel;
    int red = nav_target_rel(s, &rel) ? (int)lroundf(rel) : -1000;
    if (red != s_red) {
        s_red = red;
        lv_obj_invalidate(s_face);
    }
    struct tm t;
    if (sys_clock(&t)) {
        uk_text(s_hh, "%02d", t.tm_hour);
        uk_text(s_mm, "%02d", t.tm_min);
    } else {
        uk_text(s_hh, "--");
        uk_text(s_mm, "--");
    }
}

const dial_t dial_car_compassclock = {"compassclock", create, update, NULL, NULL, DIAL_MAIN};
