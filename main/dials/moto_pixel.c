// 摩托 · 像素导航。中间圆盘是手机推来的底图和路线（uk_map.c，车头朝上），没有底图时是一块浅青色底。
// 不做就绪页（大标志、ready）（用户：有首页了）：没导航时也显示这块地图盘和车速，
// 底部一个小胶囊写连接状态（no link / ready / CRUISE），断开是红圈加 LINK LOST。
#include "uk.h"
#include "uk_map.h"
#include "app.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define C_GREEN  0x00FC00
#define C_GREY   0x7B7B7B
#define C_CYAN   0x00FCFF
#define C_RED    0xF80000
#define C_TRACK  0x0A1E60
#define C_MAP    0xBEEFF8
#define C_EDGE   0x1A4578
#define C_TRIP   0xF4FFC4
#define C_LANEBG 0x34508C
#define C_BATT_N 0x44FCB0   // 电池（地图照片取样）
#define C_READY  0x30F0A8
#define C_ROAD   0x1A4578   // 底图：道路（深蓝）
#define C_GREEN2 0x8FE0B0   //       绿地
#define C_WATER  0x5AA8F0   //       水面
#define C_YELLOW 0xF5C518
#define C_ORANGE 0xFF7A1A
#define C_PINK   0xFF2E9A
#define C_PASSED 0x90CCFF   // 走过的路线：车后那段细浅蓝线（约路线一半宽）

#define STAGE_FAR_M  500
#define STAGE_NEAR_M 100

enum { ST_NOLINK, ST_READY, ST_LOST, ST_CRUISE, ST_NAV, ST_ARRIVE };

// 底图：圆盘半径 222，车在自车三角中间 (233, 256)；每像素 1.25 米，车到盘边最远约 309 m。
// 像素风：底图按 3×3 屏幕像素一个大像素画（uk_map.h block）。路线、终点、红绿灯、电子眼、本车也按同一套格子
// 写进地图像素（map_marks，uk_map.h mark），跟着地图转和平移；四色底图时 uk_map 不再自己画平滑路线
static void map_marks(const uk_map_px_t *p);
static const uk_map_style_t MAP = {0, 0, UK_W, UK_W, 222, UK_C, 256, 1.25f, {C_MAP, C_ROAD, C_GREEN2, C_WATER}, C_MAP,
                                   C_PINK, C_EDGE, C_PASSED, 7, 1, true, true, 4, 3, 0, 0, map_marks};

typedef struct {
    lv_obj_t *icon;
    lv_obj_t *value;
} battery_t;

static battery_t s_nav_battery;
static lv_obj_t *s_nav, *s_map, *s_mapimg, *s_north, *s_track, *s_ring, *s_state, *s_state_txt, *s_lane_bg;
static lv_obj_t *s_arrow, *s_pos;
static lv_obj_t *s_arrive, *s_status, *s_stale;
static lv_obj_t *s_trip, *s_over, *s_limit, *s_lanes, *s_road, *s_tripline, *s_eta, *s_remain, *s_tl_icon, *s_tl_n;
static lv_obj_t *s_hint, *s_hint_txt, *s_gps, *s_light, *s_cam, *s_stat1, *s_stat2, *s_stat_max;
static bool s_was_connected;

// 行程环上的路况（#u）：环从 12 点顺时针画的是「还没走的部分」，路线上 x‰ 处画在环的 (x − 已走‰) 处。
// 缓行黄、拥堵红、严重拥堵深红（同 uk.c 的 uk_trip_ring ）
static lv_obj_t *s_traf;
static struct { int n; struct { int16_t p0, p1; uint32_t c; } seg[MN_TRAF_MAX]; } s_traf_seg;

#define LANES_Y 97
#define LANES_H 26
// 转向箭头框中心和大小；距离数字左上角
#define ARROW_X 190
#define ARROW_Y 374
#define ARROW_W 68
#define ARROW_H 58
#define DIST_X  247
#define DIST_Y  355
#define CAM_MAX_M 800   // 前方多远的电子眼才显示

// 到达画面的放射光芒（静止）
static void rays_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color = lv_color_hex(0x3A0A24);
    for (int i = 0; i < 16; i++) {
        int a0 = i * 360 / 16, a1 = a0 + 6;
        d.p[0].x = UK_C; d.p[0].y = UK_C;
        d.p[1].x = UK_C + lv_trigo_cos(a0) * 260 / 32767; d.p[1].y = UK_C + lv_trigo_sin(a0) * 260 / 32767;
        d.p[2].x = UK_C + lv_trigo_cos(a1) * 260 / 32767; d.p[2].y = UK_C + lv_trigo_sin(a1) * 260 / 32767;
        lv_draw_triangle(layer, &d);
    }
}

// 位图字描边：四份 ±d px 深色字垫在下面，第 5 份是正文
typedef struct {
    lv_obj_t *box;
    lv_obj_t *l[5];
    int d;
} etext_t;

static etext_t s_speed, s_kmh, s_dnum, s_light_d, s_cam_d;

static etext_t etext(lv_obj_t *p, const lv_font_t *f, uint32_t c, int d)
{
    static const int8_t off[5][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}, {0, 0}};
    etext_t t = {.d = d};
    t.box = lv_obj_create(p);
    lv_obj_remove_style_all(t.box);
    lv_obj_remove_flag(t.box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(t.box, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    for (int i = 0; i < 5; i++)
        t.l[i] = uk_label(t.box, f, i < 4 ? C_EDGE : c, LV_ALIGN_TOP_LEFT, d + off[i][0] * d, d + off[i][1] * d);
    return t;
}

static void etext_set(etext_t t, const char *txt)
{
    for (int i = 0; i < 5; i++) uk_text(t.l[i], "%s", txt);
}

static void etext_font(etext_t t, const lv_font_t *f)
{
    if (lv_obj_get_style_text_font(t.l[4], 0) == f) return;
    for (int i = 0; i < 5; i++) lv_obj_set_style_text_font(t.l[i], f, 0);
}

// (x, y) 是正文左上角（不含描边）
static void etext_pos(etext_t t, lv_align_t align, int x, int y)
{
    lv_obj_align(t.box, align, align == LV_ALIGN_TOP_MID ? x : x - t.d, y - t.d);
}

// 当前位置：白色箭头三角，深色边，固定在地图中下方
static void pos_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    int x = a.x1 + 17, y = a.y1 + 3;
    static const int8_t edge[4][2] = {{0, -3}, {-16, 34}, {0, 27}, {16, 34}};
    static const int8_t body[4][2] = {{0, 0}, {-13, 31}, {0, 24}, {13, 31}};
    const int8_t (*pts[2])[2] = {edge, body};
    const uint32_t col[2] = {C_EDGE, 0xE8FFFF};
    lv_draw_triangle_dsc_t d;
    for (int k = 0; k < 2; k++) {
        lv_draw_triangle_dsc_init(&d);
        d.color = lv_color_hex(col[k]);
        for (int h = 0; h < 2; h++) {
            int j = h ? 3 : 1;
            d.p[0].x = x + pts[k][0][0]; d.p[0].y = y + pts[k][0][1];
            d.p[1].x = x + pts[k][j][0]; d.p[1].y = y + pts[k][j][1];
            d.p[2].x = x + pts[k][2][0]; d.p[2].y = y + pts[k][2][1];
            lv_draw_triangle(layer, &d);
        }
    }
}

// ---- 地图上的标识：按底图同一套 3×3 格子写进地图像素（uk_map.h mark），只用本表盘的颜色 ----
// 路线、终点跟着地图转；红绿灯、电子眼、本车是正立的小图标，位置跟着地图走。格子中心落在线宽、圆盘半径以内就涂，
// 和全彩帧里手机画好的路线按格子中心取样是同一个结果，四色、全彩两种底图上路线粗细一样
#define C_MK_WHITE 0xE8FFFF   // 本车、终点白边（同自车三角）
#define LIGHT_R  196          // 离圆心这么远以外的红绿灯、电子眼不画（再外面图标会被圆边切掉）
#define DEST_PIN 206          // 终点在盘外时贴着这个半径画，指出方向

static mn_cams_t s_mk_cams;   // update 里存一份，画的时候用（画地图时不读 ride_state）
static bool s_mk_nav;

typedef struct {
    float cx, cy, sn, cs;     // 本车（米）、朝向的 sin cos
} mk_view_t;

static mk_view_t mk_view(float cx, float cy, float hdg)
{
    float th = hdg * 3.14159265f / 180.0f;
    return (mk_view_t){cx, cy, sinf(th), cosf(th)};
}

// 平面坐标（米）→ 画布坐标，和 uk_map.c to_screen 同一个式子
static void mk_xy(const mk_view_t *v, float X, float Y, float *sx, float *sy)
{
    float dE = X - v->cx, dN = Y - v->cy;
    *sx = MAP.x + MAP.car_x + (dE * v->cs - dN * v->sn) / MAP.m_px;
    *sy = MAP.y + MAP.car_y - (dE * v->sn + dN * v->cs) / MAP.m_px;
}

// 离车最近的路线段 k 和段内位置 t（同 uk_map.c draw_route：和车头反向的段加 15 m，原路折返时挑正在走的那段）。
// end 不为 NULL 时顺便给出终点（米）
static void mk_near(const mn_route_t *rt, const mk_view_t *v, int *k, float *t, float *end)
{
    float bd = 1e30f;
    int32_t x = rt->x0, y = rt->y0;
    *k = 0;
    *t = 0;
    for (int i = 1; i < rt->n; i++) {
        int32_t px = x, py = y;
        motonav_route_step(rt, i, &x, &y);
        float dx = x - px, dy = y - py, l2 = dx * dx + dy * dy;
        float u = l2 > 0 ? ((v->cx - px) * dx + (v->cy - py) * dy) / l2 : 0;
        u = u < 0 ? 0 : u > 1 ? 1 : u;
        float ex = px + dx * u - v->cx, ey = py + dy * u - v->cy, d = ex * ex + ey * ey;
        if (dx * v->sn + dy * v->cs < 0) d += 15.0f * 15.0f;
        if (d < bd) {
            bd = d;
            *t = u;
            *k = i - 1;
        }
    }
    if (end) {
        end[0] = (float)x;
        end[1] = (float)y;
    }
}

// 第 i 个红绿灯（协议 2.15：i32 x, i32 y, u16 段号, u8 段内比例 0–255）。在车前面返回 true
static bool mk_light(const mn_route_t *rt, int i, int k, float t, float *X, float *Y)
{
    const uint8_t *q = rt->ld + (size_t)i * 11;
    *X = (float)(int32_t)(q[0] | q[1] << 8 | q[2] << 16 | (uint32_t)q[3] << 24);
    *Y = (float)(int32_t)(q[4] | q[5] << 8 | q[6] << 16 | (uint32_t)q[7] << 24);
    int seg = q[8] | q[9] << 8;
    return seg > k || (seg == k && q[10] / 255.0f > t + 0.02f);
}

static bool mk_in(float sx, float sy, float r)
{
    float ex = sx - UK_C, ey = sy - UK_C;
    return ex * ex + ey * ey <= r * r;
}

// 线段：格子中心离线段不超过 r 的格子涂上
static void mk_seg(const uk_map_px_t *p, float x0, float y0, float x1, float y1, float r, uint32_t col)
{
    const int B = p->block;
    int ca = (int)floorf((fminf(x0, x1) - r - MAP.x) / B), cb = (int)floorf((fmaxf(x0, x1) + r - MAP.x) / B);
    int ra = (int)floorf((fminf(y0, y1) - r - MAP.y) / B), rb = (int)floorf((fmaxf(y0, y1) + r - MAP.y) / B);
    if (ca < p->c0) ca = p->c0;
    if (cb > p->c1) cb = p->c1;
    if (ra < p->r0) ra = p->r0;
    if (rb > p->r1) rb = p->r1;
    float dx = x1 - x0, dy = y1 - y0, l2 = dx * dx + dy * dy;
    for (int rr = ra; rr <= rb; rr++) {
        float py = MAP.y + rr * B + B / 2.0f;
        for (int c = ca; c <= cb; c++) {
            float px = MAP.x + c * B + B / 2.0f;
            float u = l2 > 0 ? ((px - x0) * dx + (py - y0) * dy) / l2 : 0;
            u = u < 0 ? 0 : u > 1 ? 1 : u;
            float ex = x0 + dx * u - px, ey = y0 + dy * u - py;
            if (ex * ex + ey * ey <= r * r) uk_map_px_cell(p, c, rr, col);
        }
    }
}

// 圆点：格子中心离 (x, y) 不超过 r
static void mk_disc(const uk_map_px_t *p, float x, float y, float r, uint32_t col)
{
    mk_seg(p, x, y, x, y, r, col);
}

// 一遍路线：kind 0 走过的，1 没走的
static void mk_route(const uk_map_px_t *p, const mk_view_t *v, int k, float t, int kind, float r, uint32_t col)
{
    const mn_route_t *rt = &p->mp->route;
    const int B = p->block;
    float lo = MAP.x + p->c0 * B - r, hi = MAP.x + (p->c1 + 1) * B + r;   // 这一块（粗略剔除）
    float top = MAP.y + p->r0 * B - r, bot = MAP.y + (p->r1 + 1) * B + r;
    int32_t x = rt->x0, y = rt->y0;
    float sx, sy;
    mk_xy(v, (float)x, (float)y, &sx, &sy);
    for (int i = 1; i < rt->n; i++) {
        int32_t px = x, py = y;
        float psx = sx, psy = sy;
        motonav_route_step(rt, i, &x, &y);
        mk_xy(v, (float)x, (float)y, &sx, &sy);
        int s = i - 1;
        if (kind == 0 ? s > k : s < k) continue;
        float ax = psx, ay = psy, bx = sx, by = sy;
        if (s == k) {   // 段 k 在离车最近的点断开
            float mx, my;
            mk_xy(v, px + (x - px) * t, py + (y - py) * t, &mx, &my);
            if (kind == 0) bx = mx, by = my;
            else ax = mx, ay = my;
        }
        if ((ax < lo && bx < lo) || (ax > hi && bx > hi) || (ay < top && by < top) || (ay > bot && by > bot)) continue;
        mk_seg(p, ax, ay, bx, by, r, col);
    }
}

// 小图标：字符画，每个字符一个格子，(c, r) 是左上角格子。'.' 不画
static void mk_icon(const uk_map_px_t *p, int c, int r, const char *const *rows, int h)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; rows[j][i]; i++) {
            uint32_t col;
            switch (rows[j][i]) {
            case 'o': col = C_EDGE; break;
            case 'W': col = C_MK_WHITE; break;
            case 'R': col = C_RED; break;
            case 'Y': col = C_YELLOW; break;
            case 'G': col = C_GREEN; break;
            case 'O': col = C_ORANGE; break;
            default: continue;
            }
            uk_map_px_cell(p, c + i, r + j, col);
        }
}

// 本车：尖朝上的箭头（白身深边），11×12 格，尖在车位置上方 19 px；照原来平滑三角按格子取样的轮廓描的（浅凹口）
static const char *const CAR[] = {
    ".....o.....",
    "....oWo....",
    "....oWo....",
    "...oWWWo...",
    "...oWWWo...",
    "..oWWWWWo..",
    "..oWWWWWo..",
    ".oWWWWWWWo.",
    ".oWWWWWWWo.",
    "oWWWWoWWWWo",
    "oWWoo.ooWWo",
    "ooo.....ooo",
};
// 红绿灯：4×8 格的灯（每盏 2×2 格），下面一格杆，杆底就是灯在路上的位置
static const char *const LIGHT[] = {"oooo", "oRRo", "oRRo", "oYYo", "oYYo", "oGGo", "oGGo", "oooo", ".oo."};
// 电子眼：橙色小圆，白色镜头
static const char *const CAM[] = {".ooo.", "oOOOo", "oOWOo", "oOOOo", ".ooo."};

// 红绿灯图标左上角格子（灯在路上的位置 (sx, sy) 正上方）
static void mk_light_cell(float sx, float sy, int *c, int *r)
{
    *c = (int)floorf((sx - MAP.x) / MAP.block) - 1;
    *r = (int)floorf((sy - MAP.y) / MAP.block) - 9;
}

static void map_marks(const uk_map_px_t *p)
{
    mk_view_t v = mk_view(p->cx, p->cy, p->hdg);
    const int B = p->block;
    if (p->route) {
        const mn_route_t *rt = &p->mp->route;
        int k;
        float t, end[2];
        mk_near(rt, &v, &k, &t, end);
        // 路线：全彩帧手机已画在图上，四色底图时这里画（宽度同 MAP：走过的 4、描边每边 1、路线 7）
        if (!p->fc) {
            if (MAP.show_passed) mk_route(p, &v, k, t, 0, MAP.passed_w / 2.0f, MAP.passed);
            mk_route(p, &v, k, t, 1, MAP.route_w / 2.0f + MAP.edge_w, MAP.edge);
            mk_route(p, &v, k, t, 1, MAP.route_w / 2.0f, MAP.route);
        }
        // 前方的红绿灯
        for (int i = 0; i < rt->lights; i++) {
            float X, Y, sx, sy;
            if (!mk_light(rt, i, k, t, &X, &Y)) continue;
            mk_xy(&v, X, Y, &sx, &sy);
            if (!mk_in(sx, sy, LIGHT_R)) continue;
            int c, r;
            mk_light_cell(sx, sy, &c, &r);
            mk_icon(p, c, r, LIGHT, 9);
        }
        // 终点：路线色圆点、白边；在盘外就小一号贴着盘边画，指出方向（全彩帧手机不画终点，两种底图都在这画）
        float ex, ey;
        mk_xy(&v, end[0], end[1], &ex, &ey);
        float rr = MAP.route_w + 2;   // 同 uk_map.c 的终点
        if (!mk_in(ex, ey, MAP.clip_r - rr - 2)) {
            float dx = ex - UK_C, dy = ey - UK_C, d = sqrtf(dx * dx + dy * dy);
            ex = UK_C + dx / d * DEST_PIN;
            ey = UK_C + dy / d * DEST_PIN;
            rr = 6;
        }
        mk_disc(p, ex, ey, rr + 2, C_MK_WHITE);
        mk_disc(p, ex, ey, rr, MAP.route);
    }
    // 前方的电子眼（车后 12 px 以外算已经过了）
    for (int i = 0; s_mk_nav && i < s_mk_cams.n; i++) {
        float sx, sy;
        mk_xy(&v, s_mk_cams.cam[i].x, s_mk_cams.cam[i].y, &sx, &sy);
        if (sy > MAP.y + MAP.car_y + 12 || !mk_in(sx, sy, LIGHT_R)) continue;
        mk_icon(p, (int)floorf((sx - MAP.x) / B) - 2, (int)floorf((sy - MAP.y) / B) - 2, CAM, 5);
    }
    // 本车
    mk_icon(p, (MAP.car_x - MAP.x) / B - 5, (MAP.car_y - 19 - MAP.y) / B, CAR, 12);
}

// 前方第一个红绿灯在画布上的位置（距离数字跟着它）。没有或在盘外返回 false
static bool mk_first_light(const ride_state_t *s, float *sx, float *sy)
{
    float cx, cy, hdg;
    if (!uk_map_pose(s_mapimg, &cx, &cy, &hdg)) return false;
    bool ok = false;
    const mn_map_t *mp = ride_map_lock();
    const mn_route_t *rt = &mp->route;
    if (s->nav_active && mp->have_route && rt->frame == s->pos_frame && rt->n > 1) {
        mk_view_t v = mk_view(cx, cy, hdg);
        int k;
        float t;
        mk_near(rt, &v, &k, &t, NULL);
        for (int i = 0; i < rt->lights; i++) {
            float X, Y;
            if (!mk_light(rt, i, k, t, &X, &Y)) continue;
            mk_xy(&v, X, Y, sx, sy);
            ok = mk_in(*sx, *sy, LIGHT_R);
            break;
        }
    }
    ride_map_unlock();
    return ok;
}

// (x, y) 是电池本体左上角，w×h 是本体（不含右边正极帽）；tab = 读数垫深色底（地图上用）
// 图标用公共像素电池，正极帽 2 px，整个图标 (w + 2)×h
static battery_t battery_create(lv_obj_t *parent, int x, int y, int w, int h, uint32_t green, bool tab)
{
    lv_obj_t *icon = uk_batt(parent, UK_BATT_PIXEL, w + 2, h, green, C_EDGE);
    lv_obj_align(icon, LV_ALIGN_TOP_LEFT, x, y);
    lv_obj_t *value = uk_label(parent, &font_p5_8, green, LV_ALIGN_TOP_LEFT, x + w + 4, y + (h - 7) / 2);
    if (tab) {
        lv_obj_set_style_bg_color(value, lv_color_hex(C_EDGE), 0);
        lv_obj_set_style_bg_opa(value, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_hor(value, 2, 0);
        lv_obj_set_style_pad_ver(value, 3, 0);
        lv_obj_set_style_radius(value, 3, 0);
        lv_obj_align(value, LV_ALIGN_TOP_LEFT, x + w + 2, y);
    }
    return (battery_t){icon, value};
}

static void battery_update(battery_t battery, const ride_state_t *s)
{
    bool valid = s->sys_batt && s->sys_batt_pct >= 0 && s->sys_batt_pct <= 100;
    uk_batt_set(battery.icon, valid ? s->sys_batt_pct : -1);
    if (valid) uk_text(battery.value, "%d", s->sys_batt_pct);
    else uk_text(battery.value, "--");
}

static void nav_extras(const ride_state_t *s);

static void traf_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = (a.x1 + a.x2 + 1) / 2;
    d.center.y = (a.y1 + a.y2 + 1) / 2;
    d.radius = 231;   // 同 s_trip：外沿半径 231、宽 11
    d.width = 11;
    for (int i = 0; i < s_traf_seg.n; i++) {
        d.color = lv_color_hex(s_traf_seg.seg[i].c);
        d.start_angle = (270 + s_traf_seg.seg[i].p0 * 360 / 1000) % 360;
        d.end_angle = (270 + s_traf_seg.seg[i].p1 * 360 / 1000) % 360;
        if (d.start_angle != d.end_angle) lv_draw_arc(lv_event_get_layer(e), &d);
    }
}

// 按已走‰ pm 把路况段换到环上；没变不重画
static void traf_set(const ride_state_t *s, int pm, bool show)
{
    int n = 0;
    for (int i = 0; show && i < s->traf.n; i++) {
        int a, b;
        if (!motonav_traf_span(&s->prog, s->traf.seg[i].a, s->traf.seg[i].b, &a, &b)) continue;
        uint8_t st = s->traf.seg[i].st;
        uint32_t c = st >= 4 ? 0x900000 : st == 3 ? 0xE81C20 : 0xFFB400;
        if (n < MN_TRAF_MAX && (s_traf_seg.seg[n].p0 != a - pm || s_traf_seg.seg[n].p1 != b - pm || s_traf_seg.seg[n].c != c)) {
            s_traf_seg.seg[n].p0 = (int16_t)(a - pm);
            s_traf_seg.seg[n].p1 = (int16_t)(b - pm);
            s_traf_seg.seg[n].c = c;
            lv_obj_invalidate(s_traf);
        }
        n++;
    }
    if (n != s_traf_seg.n) {
        s_traf_seg.n = n;
        lv_obj_invalidate(s_traf);
    }
    uk_show(s_traf, n > 0);
}
static void arrive_stats(const ride_state_t *s);

static void create(lv_obj_t *p)
{
    s_was_connected = false;

    // 地图页（导航、巡航、没连上都是这一页）：浅青底盘、底图和路线、当前位置三角、指北
    s_nav = lv_obj_create(p);
    lv_obj_remove_style_all(s_nav);
    lv_obj_set_size(s_nav, UK_W, UK_W);
    s_map = uk_dot(s_nav, 222, C_MAP, LV_ALIGN_CENTER, 0, 0);
    s_mapimg = uk_map(s_nav, &MAP);
    // 当前位置三角：地图画出来时车标改画进地图像素（map_marks），这个藏起来
    s_pos = lv_obj_create(s_nav);
    lv_obj_remove_style_all(s_pos);
    lv_obj_set_size(s_pos, 34, 40);
    lv_obj_set_pos(s_pos, 233 - 17, 240 - 3);
    lv_obj_add_event_cb(s_pos, pos_draw, LV_EVENT_DRAW_MAIN, NULL);
    // 指北：有位置时写 N、跟着朝向转（地图车头朝上），没有位置时「--」
    lv_obj_t *compass = uk_dot(s_nav, 12, C_EDGE, LV_ALIGN_CENTER, 196, -31);
    s_north = uk_label(compass, &font_p5_8, 0xD8F4FF, LV_ALIGN_CENTER, 0, 0);
    lv_label_set_text(s_north, "--");
    lv_obj_set_style_transform_pivot_x(s_north, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(s_north, lv_pct(50), 0);

    s_track = uk_arc(s_nav, 231, 11, 270, 360, C_TRACK, C_TRACK);
    s_trip = uk_arc(s_nav, 231, 11, 270, 360, 0, C_TRIP);
    lv_obj_set_style_arc_rounded(s_trip, true, LV_PART_INDICATOR);
    s_traf = lv_obj_create(s_nav);
    lv_obj_remove_style_all(s_traf);
    lv_obj_remove_flag(s_traf, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_traf, 2 * 231, 2 * 231);
    lv_obj_center(s_traf);
    lv_obj_add_event_cb(s_traf, traf_draw, LV_EVENT_DRAW_MAIN, NULL);
    s_traf_seg.n = 0;
    uk_show(s_traf, false);
    s_over = uk_arc(s_nav, 233, 5, 0, 360, 0xF02020, 0xF02020);
    s_ring = uk_arc(s_nav, 231, 11, 270, 360, 0, C_TRIP);
    lv_obj_set_style_arc_rounded(s_ring, true, LV_PART_INDICATOR);
    s_nav_battery = battery_create(s_nav, 186, 12, 26, 13, C_BATT_N, true);
    s_speed = etext(s_nav, &font_p5_32, C_CYAN, 2);
    s_kmh = etext(s_nav, &font_p5_8, C_CYAN, 1);
    etext_set(s_kmh, "km/h");

    // 箭头：共用默认拐法，外面 2 px 深色描边（共用箭头的描边是整体外扩一圈，拐角、箭头头处一样粗）
    uk_arrow_style_t style = uk_arrow_default_style;
    style.radius = 1.4f;   // 描边占地方：半径放大一点，掉头时箭头头和根部杆的描边不粘在一起
    style.outline = 2;
    style.outline_color = C_EDGE;
    s_arrow = uk_arrow(s_nav, ARROW_W + 4, ARROW_H + 4, 1);
    lv_obj_align(s_arrow, LV_ALIGN_CENTER, ARROW_X - UK_C, ARROW_Y - UK_C);
    uk_arrow_set_style(s_arrow, &style);
    s_dnum = etext(s_nav, &font_p5_40, 0xFFFFFF, 2);
    s_limit = uk_limit(s_nav, 342, 76);
    s_lane_bg = uk_box(s_nav, 80, 43, 9, C_LANEBG, 0, LV_ALIGN_TOP_MID, 0, LANES_Y - 9);
    s_lanes = uk_lanes(s_nav, 130, LANES_H, LANES_Y);
    s_road = uk_timg(s_nav, 0, 300, 0xDD);

    // 底部行程行：到达时刻 · 剩余里程 · 红绿灯图标 + 个数，半透明深色底
    s_tripline = lv_obj_create(s_nav);
    lv_obj_remove_style_all(s_tripline);
    lv_obj_remove_flag(s_tripline, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_tripline, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_tripline, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_tripline, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_tripline, 6, 0);
    lv_obj_set_style_pad_hor(s_tripline, 6, 0);
    lv_obj_set_style_pad_ver(s_tripline, 3, 0);
    lv_obj_set_style_radius(s_tripline, 12, 0);
    lv_obj_set_style_bg_color(s_tripline, lv_color_hex(0x101010), 0);
    lv_obj_set_style_bg_opa(s_tripline, LV_OPA_80, 0);
    lv_obj_align(s_tripline, LV_ALIGN_TOP_MID, 0, 417);
    s_eta = uk_label(s_tripline, &font_p5_16, 0xFFFFFF, LV_ALIGN_DEFAULT, 0, 0);
    s_remain = uk_label(s_tripline, &font_p5_16, 0xFFFFFF, LV_ALIGN_DEFAULT, 0, 0);
    s_tl_icon = uk_light_icon(s_tripline, 14, 0, 0);
    s_tl_n = uk_label(s_tripline, &font_p5_16, 0xFFFFFF, LV_ALIGN_DEFAULT, 0, 0);

    // 左：红绿灯距离；右：前方电子眼
    s_light = uk_light_icon(s_nav, 28, 218, 161);
    s_light_d = etext(s_nav, &font_p5_16, 0xFFFFFF, 1);
    s_cam = uk_cam_icon(s_nav, 30, 350, 246);   // 让开 y190 的提示条
    s_cam_d = etext(s_nav, &font_p5_16, 0xFFFFFF, 1);

    // 提示条和 GPS 弱
    s_hint = uk_box(s_nav, 10, 28, 13, 0x101010, 0, LV_ALIGN_TOP_MID, 0, 190);
    lv_obj_set_style_bg_opa(s_hint, LV_OPA_80, 0);
    lv_obj_set_size(s_hint, LV_SIZE_CONTENT, 28);
    lv_obj_set_style_pad_hor(s_hint, 12, 0);
    s_hint_txt = uk_label(s_hint, &font_p5_16, 0xFFFFFF, LV_ALIGN_CENTER, 0, 1);
    s_gps = uk_dot(s_nav, 19, 0x000000, LV_ALIGN_TOP_LEFT, UK_C - 128 - 19, 150 - 19);
    uk_dot(s_gps, 17, 0x424242, LV_ALIGN_CENTER, 0, 0);
    lv_label_set_text(uk_label(s_gps, &font_p5_8, 0xFF7A1A, LV_ALIGN_CENTER, 0, 0), "GPS");
    static const lv_point_precise_t slash[] = {{8, 28}, {30, 10}};
    lv_obj_t *sl = lv_line_create(s_gps);
    lv_line_set_points(sl, slash, 2);
    lv_obj_set_style_line_color(sl, lv_color_hex(C_RED), 0);
    lv_obj_set_style_line_width(sl, 2, 0);

    // 没导航时底部的状态胶囊（no link / ready / CRUISE），位置同导航时的行程行
    s_state = uk_box(s_nav, 10, 26, 13, 0x101010, 0, LV_ALIGN_TOP_MID, 0, 415);
    lv_obj_set_style_bg_opa(s_state, LV_OPA_80, 0);
    lv_obj_set_size(s_state, LV_SIZE_CONTENT, 26);
    lv_obj_set_style_pad_hor(s_state, 12, 0);
    s_state_txt = uk_label(s_state, &font_p5_16, C_GREY, LV_ALIGN_CENTER, 0, 1);

    // 到达页
    s_arrive = lv_obj_create(p);
    lv_obj_remove_style_all(s_arrive);
    lv_obj_set_size(s_arrive, UK_W, UK_W);
    lv_obj_add_event_cb(s_arrive, rays_draw, LV_EVENT_DRAW_MAIN, NULL);
    uk_segs_set(uk_segs(s_arrive, 225, 6, 0, 360, 24, 7), 24,
                (const uint32_t[24]){C_PINK, C_CYAN, C_PINK, C_CYAN, C_PINK, C_CYAN, C_PINK, C_CYAN,
                                     C_PINK, C_CYAN, C_PINK, C_CYAN, C_PINK, C_CYAN, C_PINK, C_CYAN,
                                     C_PINK, C_CYAN, C_PINK, C_CYAN, C_PINK, C_CYAN, C_PINK, C_CYAN},
                0, 0);
    lv_obj_t *flag = uk_arrow(s_arrive, 150, 150, 1);
    lv_obj_align(flag, LV_ALIGN_TOP_MID, 0, 92);
    uk_arrow_set(flag, UK_ARW_ARRIVE, 0, 0xFFFFFF, 0);
    lv_label_set_text(uk_label(s_arrive, &font_p5_40, 0xFFFFFF, LV_ALIGN_TOP_MID, 0, 262), "ARRIVED");
    s_stat1 = uk_label(s_arrive, &font_p5_16, C_CYAN, LV_ALIGN_TOP_MID, 0, 319);
    s_stat2 = uk_label(s_arrive, &font_p5_16, C_CYAN, LV_ALIGN_TOP_MID, 0, 342);
    s_stat_max = uk_label(s_arrive, &font_p5_16, C_YELLOW, LV_ALIGN_TOP_MID, 0, 365);

    s_stale = uk_alert(p, &font_p5_24, 412);   // 数据中断 NO DATA、断开 LINK LOST
}

static void update(const ride_state_t *s)
{
    int st;
    if (!s->phone_connected) st = s_was_connected ? ST_LOST : ST_NOLINK;
    else if (s->nav_active) st = s->nav_dir == 'A' ? ST_ARRIVE : ST_NAV;
    else st = uk_speed_ok(s) ? ST_CRUISE : ST_READY;
    if (s->phone_connected) s_was_connected = true;

    uk_show(s_nav, st != ST_ARRIVE);
    uk_show(s_arrive, st == ST_ARRIVE);
    uk_alert_set(s_stale, st == ST_NAV && uk_nav_stale(s) ? "NO DATA" : st == ST_LOST ? "LINK LOST" : NULL);

    if (st == ST_ARRIVE) {
        arrive_stats(s);
        return;
    }

    // 地图上的电子眼（map_marks 画）：只在导航中、坐标系对得上；变了要重画地图
    mn_cams_t cams = s->cams;
    if (!s->pos_ok || cams.frame != s->pos_frame) cams.n = 0;
    bool nav = st == ST_NAV;
    bool mk_changed = nav != s_mk_nav || memcmp(&cams, &s_mk_cams, sizeof cams) != 0;
    s_mk_cams = cams;
    s_mk_nav = nav;
    int what = uk_map_update(s_mapimg, s);
    if (what && mk_changed) lv_obj_invalidate(s_mapimg);
    uk_show(s_pos, what == 0);
    uk_text(s_north, "%s", s->pos_ok ? "N" : "--");
    // 指北标记跟地图平滑过的朝向转（地图没画时用 #p 原值）
    float hdg = uk_map_hdg(s_mapimg, (float)(((s->pos_hdg % 360) + 360) % 360));
    lv_obj_set_style_transform_rotation(s_north, s->pos_ok ? -(int32_t)lroundf(hdg * 10) : 0, 0);

    // 没导航：地图盘照常，转向箭头、距离、车道这些不画，底部胶囊写状态（断开时是红圈 LINK LOST，不要胶囊）
    bool cruise = st != ST_NAV;
    uk_show(s_state, cruise && st != ST_LOST);
    if (cruise) {
        uk_text(s_state_txt, "%s", st == ST_READY ? "ready" : st == ST_CRUISE ? "CRUISE" : "no link");
        uk_color(s_state_txt, st == ST_READY ? C_READY : st == ST_CRUISE ? C_CYAN : C_GREY);
    }
    bool over = uk_over_speed(s);
    int sx = cruise ? (s->cam_limit > 0 ? -33 : 0) : -25;
    char sp[8];
    if (uk_speed_ok(s)) snprintf(sp, sizeof sp, "%d", uk_speed(s));
    else snprintf(sp, sizeof sp, "--");
    etext_set(s_speed, sp);
    uk_color(s_speed.l[4], over ? C_RED : C_CYAN);
    uk_color(s_kmh.l[4], over ? 0xFF8080 : C_CYAN);
    etext_pos(s_speed, LV_ALIGN_TOP_MID, sx, 39);
    etext_pos(s_kmh, LV_ALIGN_TOP_MID, sx, 75);
    uk_limit_set(s_limit, s, over);
    uk_show(s_over, over);
    battery_update(s_nav_battery, s);

    uk_show(s_arrow, !cruise);
    uk_show(s_dnum.box, !cruise);
    uk_show(s_track, false);
    uk_show(s_ring, false);
    if (cruise) {
        uk_show(s_trip, false);
        traf_set(s, 0, false);
        uk_show(s_lanes, false);
        uk_show(s_lane_bg, false);
        uk_show(s_road, false);
        uk_show(s_tripline, false);
        uk_show(s_hint, false);
        uk_show(s_gps, false);
        uk_show(s_light, false);
        uk_show(s_light_d.box, false);
        uk_show(s_cam, false);
        uk_show(s_cam_d.box, false);
        return;
    }
    nav_extras(s);

    int deg, m = s->nav_dist_m;
    uk_arw_t kind = uk_nav_arrow(s, &deg);
    bool straight = kind == UK_ARW_TURN && deg == 0;
    bool far = m > STAGE_FAR_M;
    bool near = m >= 0 && m <= STAGE_NEAR_M;
    uint32_t arrow_color = !straight && near ? C_ORANGE : 0xFFFFFF;
    uk_arrow_set(s_arrow, kind, deg, arrow_color, 0);

    int progress = uk_trip_permille(s);
    bool countdown = !straight && !far && m >= 0;
    bool trip = !countdown && progress >= 0;
    uk_show(s_track, trip || !straight);
    uk_show(s_trip, trip);
    if (trip) uk_arc_set(s_trip, 1000 - progress);
    traf_set(s, progress, trip);
    if (countdown) {
        uk_show(s_ring, true);
        uk_arc_color(s_ring, near ? C_ORANGE : C_TRIP);
        uk_arc_set(s_ring, (STAGE_FAR_M - m) * 1000 / STAGE_FAR_M);
    }

    // 距离和单位一行 5×7 像素字。4 个字符以内 40 号（每点 5 px），长了降 32、24 号，保证不出圆
    char num[12], txt[20];
    const char *unit = "";
    if (m < 0) snprintf(num, sizeof num, "--");
    else uk_dist(m, num, sizeof num, &unit);
    snprintf(txt, sizeof txt, "%s%s", num, unit);
    size_t len = strlen(txt);
    etext_font(s_dnum, len <= 4 ? &font_p5_40 : len <= 5 ? &font_p5_32 : &font_p5_24);
    etext_set(s_dnum, txt);
    etext_pos(s_dnum, LV_ALIGN_TOP_LEFT, DIST_X, DIST_Y + (len <= 4 ? 0 : len <= 5 ? 4 : 7));
}

// 车道、路名、行程行、红绿灯、电子眼、提示条（导航中，不含巡航）
static void nav_extras(const ride_state_t *s)
{
    uk_lanes_set(s_lanes, &s->lanes);
    uk_show(s_lane_bg, s->lanes.n > 0);
    if (s->lanes.n > 0) {
        float lw = fminf(36.0f * LANES_H / 32, 130.0f / s->lanes.n);
        lv_obj_set_width(s_lane_bg, (int)(lw * s->lanes.n) + 16);
    }
    uk_timg_update(s_road, s);

    uk_show(s_tripline, s->trip_on);
    if (s->trip_on) {
        char eta[8], rem[16];
        uk_trip_text(s, eta, sizeof eta, rem, sizeof rem);
        uk_text(s_eta, "%s", eta);
        uk_text(s_remain, "%s", rem);
        uk_show(s_tl_icon, s->trip_lights > 0);
        uk_show(s_tl_n, s->trip_lights > 0);
        uk_text(s_tl_n, "%d", s->trip_lights);
    }

    char num[12];
    const char *unit;
    // 红绿灯：路线上有它的位置时灯画在地图上（map_marks），距离写在第一个灯旁边；没有位置时照旧固定在上方
    bool light = s->light_dist_m >= 0;
    float lx = 0, ly = 0;
    bool onmap = light && mk_first_light(s, &lx, &ly);
    uk_show(s_light, light && !onmap);
    uk_show(s_light_d.box, light);
    if (light) {
        char txt[20];
        uk_dist(s->light_dist_m, num, sizeof num, &unit);
        snprintf(txt, sizeof txt, "%s%s", num, unit);
        etext_set(s_light_d, txt);
        if (!onmap) {
            etext_pos(s_light_d, LV_ALIGN_TOP_LEFT, 230, 152);
        } else {
            // 灯图标 4 格宽（12 px）：数字放右边、和灯顶齐，靠近右边盘沿时放左边
            int c, r;
            mk_light_cell(lx, ly, &c, &r);
            lv_obj_update_layout(s_light_d.box);
            int w = lv_obj_get_width(s_light_d.box) - 2 * s_light_d.d;
            int x = MAP.x + (c + 4) * MAP.block + 3, y = MAP.y + r * MAP.block;
            if (x + w > UK_C + 170) x = MAP.x + c * MAP.block - 3 - w;
            etext_pos(s_light_d, LV_ALIGN_TOP_LEFT, x, y);
        }
    }
    int cd, ci = s->pos_ok ? motonav_cam_ahead(&s->cams, s->pos_frame, s->pos_x, s->pos_y, s->pos_hdg, CAM_MAX_M, &cd)
                           : -1;
    uk_show(s_cam, ci >= 0);
    uk_show(s_cam_d.box, ci >= 0);
    if (ci >= 0) {
        uk_cam_icon_set(s_cam, s->cams.cam[ci].icon, s->cams.cam[ci].limit);
        uk_dist(cd, num, sizeof num, &unit);
        char txt[20];
        snprintf(txt, sizeof txt, "%s%s", num, unit);
        etext_set(s_cam_d, txt);
        etext_pos(s_cam_d, LV_ALIGN_TOP_MID, 350 - UK_C, 266);
    }

    uint32_t hc;
    const char *hint = uk_hint(s, &hc);
    uk_show(s_hint, hint != NULL);
    if (hint) {
        uk_text(s_hint_txt, "%s", hint);
        uk_color(s_hint_txt, hc);
    }
    uk_show(s_gps, s->gps_weak);
}

static void arrive_stats(const ride_state_t *s)
{
    bool have = s->stat_ms && s->arrive_ms && llabs(s->arrive_ms - s->stat_ms) < 30000;
    int m = s->stat_m;
    if (!have || m < 0) uk_text(s_stat1, "--");
    else if (m >= 1000) uk_text(s_stat1, "%d.%d km", m / 1000, m % 1000 / 100);
    else uk_text(s_stat1, "%d m", m);
    if (have && s->stat_min >= 0) uk_text(s_stat2, "%d min", s->stat_min);
    else uk_text(s_stat2, "--");
    if (have && s->stat_max_kmh >= 0) uk_text(s_stat_max, "MAX %d km/h", s->stat_max_kmh);
    else uk_text(s_stat_max, "MAX --");
}

const dial_t dial_moto_pixel = {"pixel", create, update, NULL, NULL, DIAL_MAIN, .own_stale = true};
