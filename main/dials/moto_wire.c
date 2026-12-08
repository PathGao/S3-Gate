// 摩托 · 线框地图：顶部车道方块、左右分段弧、中间线框道路和本车、底部距离和转向箭头。
// 两套配色，点屏幕切换：0 蓝，1 黑底青绿。
// 中间线框：手机推来的底图和路线（uk_map.c，'M' type 3 四类颜色 / type 5 全彩帧、type 2 路线），车头朝上、跟着 #p 朝向转。
// 线框画法：街区、绿地、水面都涂底色，只留道路一种颜色；路线照原来的两层（亮芯 + 描边）。
// 没有位置或底图时中间是空的（只剩底色，本车也不画），不画示意路网。
// 三条弧的含义和 M04、M05、M07 统一（用户定，2026-12-07）：
// 左弧 = 行程进度（圆点从顶往下走，走过的部分亮），顶弧 = 倾角（圆点在正中 = 车身直立，右倾往右，±60° 到两端），
// 右弧 = 离下个路口的进度（junc.h：换到新路口时圆点在下端，走到路口时到上端）。
// 三条弧都照 M05 是「条 点 条」，三个圆点同一大小（半径 6）、同一配色（pal.dot）；
// 没有数据（没倾角、没行程、不在导航）时圆点停在弧的正中、40% 透明。
// 原来右弧是车速，车速现在只看底部的「km/h」字。
// 不画左上的 CPU 占用字（用户定，2026-12-08）。
#include <math.h>
#include <string.h>
#include "uk.h"
#include "app.h"
#include "junc.h"
#include "uk_map.h"

typedef struct {
    uint32_t bg, road, route_edge, route_core;
    uint32_t arc_lit, arc_off, arc_right, arc_top, dot;
    uint32_t tile, tile_border, tile_rec, tile_rec_border, chev, chev_rec;
    uint32_t car_ring, car_fill, car_arrow;
    uint32_t num, speed;
    const lv_font_t *num_font;   // 04 的距离是 Lato Bold，05 是 Lato Regular
} pal_t;

static const pal_t PAL[2] = {
    {   // 04 蓝
        .bg = 0x02061E, .road = 0x6A8CCF, .route_edge = 0x86AEDD, .route_core = 0xC8E2EA,
        .arc_lit = 0xC8E2E0, .arc_off = 0xA6B4E2, .arc_right = 0xC8D2E0, .arc_top = 0xD0DAE2, .dot = 0xDFE0DE,
        .tile = 0x0546A0, .tile_border = 0x3C70B8, .tile_rec = 0x0B77E6, .tile_rec_border = 0x4DA0EC,
        .chev = 0xAECBF5, .chev_rec = 0xD2E8FC,
        .car_ring = 0xDCDBE2, .car_fill = 0x0386E5, .car_arrow = 0xE3DADB,
        .num = 0xF2F2F2, .speed = 0xE8E8EE, .num_font = &font_latob_60,
    },
    {   // 05 黑底青绿
        .bg = 0x000000, .road = 0x4E5458, .route_edge = 0x4FA890, .route_core = 0x66D3A0,
        .arc_lit = 0x62DA95, .arc_off = 0x6A7480, .arc_right = 0x6A7480, .arc_top = 0x6A7480, .dot = 0xE4EAEA,
        .tile = 0x02141C, .tile_border = 0x16222A, .tile_rec = 0x034E72, .tile_rec_border = 0x1E6A90,
        .chev = 0x8E9AA4, .chev_rec = 0xAADDF4,
        .car_ring = 0xE0F0F8, .car_fill = 0x0F4F74, .car_arrow = 0xEAF8FF,
        .num = 0xFFFFFF, .speed = 0x949997, .num_font = &font_lato_60d,
    },
};

enum {
    CAR_X = 232, CAR_Y = 272, CAR_D = 46,
    ARC_R = 206, ARC_W = 12,                  // 弧外沿半径、宽
    L_TOP = 206, L_BOT = 156,                 // 左弧：顶端角度、底端角度
    R_BOT = 18, R_TOP = -16,                  // 右弧：底端、顶端
    GAP = 4,                                  // 圆点两侧留空（度）
    TILES = 5,
    TILE_RI = 135, TILE_RO = 179, TILE_RAD = 7, TILE_BW = 2,   // 车道块内外半径（以屏心为圆心）、圆角、边框
};
// 地图比例：每屏幕像素 1.2 米（同 M03，手机每 300 m 推一张 1.24 km 见方的图，车到圆边最远约 330 m）
#define MAP_M_PX 1.2f
#define TILE_STEP 18.5f
#define TILE_HALF 8.0f   // 半张角：中半径 157 处宽 44

static int s_pal;
static lv_obj_t *s_bg, *s_map;
static uk_map_style_t s_mst;   // 当前配色的地图样式（map_style 填）
// 地图叠加（G5）：深底配色，原路线压暗的道路蓝；限速牌在左弧里面，巡航标签在车速和底部距离之间
static const uk_map_ovl_t OVL = UK_OVL_DARK(0x2C3A66, 0xDFE0DE);
static const uk_map_hud_t HUD = {108, 190, 229, 6, 336, 0xF2F2F2, 0x0546A0, &font_mb_28};
static lv_obj_t *s_hud;
static lv_obj_t *s_top[2], *s_top_dot, *s_l_lit, *s_l_off, *s_l_off2, *s_l_dot, *s_r_a, *s_r_b, *s_r_dot;
static junc_t s_junc;
static lv_obj_t *s_lanes, *s_chev[TILES], *s_car, *s_speed, *s_num, *s_unit, *s_arrow;
static lv_point_precise_t s_chev_pts[TILES][3];
static int s_lit_n, s_tile_rec[TILES], s_tile_n;
static float s_tile_deg[TILES];

static lv_obj_t *mkline(lv_obj_t *p, int w)
{
    lv_obj_t *l = lv_line_create(p);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_rounded(l, true, 0);
    return l;
}

static lv_obj_t *mkarc(lv_obj_t *p)
{
    lv_obj_t *a = uk_arc(p, ARC_R, ARC_W, 0, 10, 0x808080, 0x808080);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_MAIN);
    return a;
}

// 弧段：从角度 a 到 b（a<b），太短就藏起来
static void arc_span(lv_obj_t *a, int from, int to)
{
    if (to - from < 2) { uk_show(a, false); return; }
    uk_show(a, true);
    lv_arc_set_rotation(a, (from % 360 + 360) % 360);
    lv_arc_set_bg_angles(a, 0, to - from);
}

static void dot_at(lv_obj_t *d, float deg)
{
    float r = ARC_R - ARC_W / 2.0f, a = deg * 3.14159265f / 180;
    lv_obj_set_pos(d, (int)lroundf(UK_C + r * cosf(a)) - 6, (int)lroundf(UK_C + r * sinf(a)) - 6);
}

// 本车：白圈蓝底，中间白色导航箭头（两个三角拼出尾部缺口）
static void car_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_layer_t *L = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    float cx = (a.x1 + a.x2 + 1) / 2.0f, cy = (a.y1 + a.y2 + 1) / 2.0f;
    static const float pt[4][2] = {{0, -13}, {-10, 10}, {0, 5}, {10, 10}};
    for (int k = 0; k < 2; k++) {
        lv_draw_triangle_dsc_t d;
        lv_draw_triangle_dsc_init(&d);
        int j = k ? 3 : 1;
        d.p[0].x = (int32_t)lroundf(cx + pt[0][0]); d.p[0].y = (int32_t)lroundf(cy + pt[0][1]);
        d.p[1].x = (int32_t)lroundf(cx + pt[j][0]); d.p[1].y = (int32_t)lroundf(cy + pt[j][1]);
        d.p[2].x = (int32_t)lroundf(cx + pt[2][0]); d.p[2].y = (int32_t)lroundf(cy + pt[2][1]);
        d.color = lv_color_hex(PAL[s_pal].car_arrow);
        lv_draw_triangle(L, &d);
    }
}

// ---- 车道块：沿圆周排列的倒梯形（外边长、内边短，两条侧边沿半径指向屏心），四角圆 ----
// 逐行扫描填充，每行竖向 4 次采样，边缘像素按覆盖比例半透明（抗锯齿）
typedef struct { float x, y; } fpt_t;
#define PI_F 3.14159265f

// 凸多边形每条边向内平移 d，相邻两条平移后的边求交点
static void poly_inset(const fpt_t *v, int n, float d, fpt_t *o)
{
    float area = 0;
    for (int i = 0; i < n; i++) area += v[i].x * v[(i + 1) % n].y - v[(i + 1) % n].x * v[i].y;
    float sg = area > 0 ? 1.0f : -1.0f;
    for (int i = 0; i < n; i++) {
        fpt_t p0 = v[(i + n - 1) % n], p1 = v[i], p2 = v[(i + 1) % n];
        float ax = p1.x - p0.x, ay = p1.y - p0.y, la = sqrtf(ax * ax + ay * ay);
        float bx = p2.x - p1.x, by = p2.y - p1.y, lb = sqrtf(bx * bx + by * by);
        float nax = -sg * ay / la, nay = sg * ax / la, nbx = -sg * by / lb, nby = sg * bx / lb;
        float k = d / (1 + nax * nbx + nay * nby);
        o[i] = (fpt_t){p1.x + (nax + nbx) * k, p1.y + (nay + nby) * k};
    }
}

// 凸多边形四角倒圆（半径 r），每个角 8 段
static int poly_round(const fpt_t *v, int n, float r, fpt_t *o)
{
    int m = 0;
    for (int i = 0; i < n; i++) {
        fpt_t p = v[(i + n - 1) % n], c = v[i], q = v[(i + 1) % n];
        float ax = p.x - c.x, ay = p.y - c.y, bx = q.x - c.x, by = q.y - c.y;
        float la = sqrtf(ax * ax + ay * ay), lb = sqrtf(bx * bx + by * by);
        ax /= la; ay /= la; bx /= lb; by /= lb;
        float th = acosf(ax * bx + ay * by), t = r / tanf(th / 2);
        float hx = ax + bx, hy = ay + by, hl = sqrtf(hx * hx + hy * hy);
        float cx = c.x + hx / hl * r / sinf(th / 2), cy = c.y + hy / hl * r / sinf(th / 2);
        float a0 = atan2f(c.y + ay * t - cy, c.x + ax * t - cx), a1 = atan2f(c.y + by * t - cy, c.x + bx * t - cx);
        float dd = a1 - a0;
        while (dd > PI_F) dd -= 2 * PI_F;
        while (dd < -PI_F) dd += 2 * PI_F;
        for (int k = 0; k <= 8; k++) o[m++] = (fpt_t){cx + r * cosf(a0 + dd * k / 8), cy + r * sinf(a0 + dd * k / 8)};
    }
    return m;
}

static void px_run(lv_layer_t *L, int x1, int x2, int y, uint32_t c, lv_opa_t opa)
{
    if (x2 < x1 || opa < 4) return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(c);
    d.bg_opa = opa;
    lv_area_t a = {x1, y, x2, y};
    lv_draw_rect(L, &d, &a);
}

static void poly_fill(lv_layer_t *L, const fpt_t *p, int n, uint32_t c)
{
    float y0 = 1e9f, y1 = -1e9f;
    for (int i = 0; i < n; i++) { if (p[i].y < y0) y0 = p[i].y; if (p[i].y > y1) y1 = p[i].y; }
    int ya = LV_MAX((int)floorf(y0), L->_clip_area.y1), yb = LV_MIN((int)ceilf(y1), L->_clip_area.y2);
    for (int y = ya; y <= yb; y++) {
        float xl[4], xr[4], lo = 1e9f, hi = -1e9f, il = -1e9f, ir = 1e9f;
        for (int s = 0; s < 4; s++) {
            float yc = y + (s + 0.5f) / 4;
            xl[s] = 1e9f; xr[s] = -1e9f;
            for (int i = 0; i < n; i++) {
                fpt_t a = p[i], b = p[(i + 1) % n];
                if ((a.y <= yc && b.y > yc) || (b.y <= yc && a.y > yc)) {
                    float x = a.x + (yc - a.y) * (b.x - a.x) / (b.y - a.y);
                    if (x < xl[s]) xl[s] = x;
                    if (x > xr[s]) xr[s] = x;
                }
            }
            if (xl[s] < lo) lo = xl[s];
            if (xr[s] > hi) hi = xr[s];
            if (xl[s] > il) il = xl[s];
            if (xr[s] < ir) ir = xr[s];
        }
        if (hi < lo) continue;
        int fa = (int)ceilf(il), fb = (int)floorf(ir) - 1;   // 四个采样都盖满的像素
        if (fb < fa) { fa = (int)ceilf(hi); fb = fa - 1; }
        px_run(L, fa, fb, y, c, LV_OPA_COVER);
        for (int x = (int)floorf(lo); x <= (int)ceilf(hi) - 1; x++) {
            if (x >= fa && x <= fb) continue;
            float cov = 0;
            for (int s = 0; s < 4; s++) {
                float l = LV_MAX((float)x, xl[s]), r = LV_MIN((float)x + 1, xr[s]);
                if (r > l) cov += r - l;
            }
            px_run(L, x, x, y, c, (lv_opa_t)lroundf(cov / 4 * 255));
        }
    }
}

// 一块车道块的轮廓：中心角 deg（270 = 正上），半张角 half，内外半径，向内缩 inset，圆角 rad
static int tile_poly(float deg, float half, float r_in, float r_out, float inset, float rad, fpt_t *o)
{
    float a0 = (deg - half) * PI_F / 180, a1 = (deg + half) * PI_F / 180;
    fpt_t v[4] = {
        {UK_C + r_out * cosf(a0), UK_C + r_out * sinf(a0)}, {UK_C + r_out * cosf(a1), UK_C + r_out * sinf(a1)},
        {UK_C + r_in * cosf(a1), UK_C + r_in * sinf(a1)}, {UK_C + r_in * cosf(a0), UK_C + r_in * sinf(a0)},
    }, w[4];
    poly_inset(v, 4, inset, w);
    return poly_round(w, 4, LV_MAX(rad - inset, 1.0f), o);
}

static void lanes_draw(lv_event_t *e)
{
    lv_layer_t *L = lv_event_get_layer(e);
    const pal_t *P = &PAL[s_pal];
    fpt_t pt[4 * 9];
    for (int i = 0; i < s_tile_n; i++) {
        bool rec = s_tile_rec[i];
        int n = tile_poly(s_tile_deg[i], TILE_HALF, TILE_RI, TILE_RO, 0, TILE_RAD, pt);
        poly_fill(L, pt, n, rec ? P->tile_rec_border : P->tile_border);
        n = tile_poly(s_tile_deg[i], TILE_HALF, TILE_RI, TILE_RO, TILE_BW, TILE_RAD, pt);
        poly_fill(L, pt, n, rec ? P->tile_rec : P->tile);
    }
}

static lv_obj_t *txt(lv_obj_t *p, const lv_font_t *f, uint32_t c, int align, int x, int base)
{
    int top = base - (f->line_height - f->base_line);
    if (align < 0) return uk_label(p, f, c, LV_ALIGN_TOP_LEFT, x, top);
    if (align > 0) return uk_label(p, f, c, LV_ALIGN_TOP_RIGHT, x - UK_W, top);
    return uk_label(p, f, c, LV_ALIGN_TOP_MID, x - UK_C, top);
}

// 线框：街区、绿地、水面都是底色，只有道路一种颜色；路线亮芯宽 6、两边各 3 px 描边（原来的 12 / 6 两层线）
static void map_style(void)
{
    const pal_t *P = &PAL[s_pal];
    s_mst = (uk_map_style_t){0, 0, UK_W, UK_W, 0, CAR_X, CAR_Y, MAP_M_PX, {P->bg, P->road, P->bg, P->bg}, P->bg,
                             P->route_core, P->route_edge, 0, 6, 3, false, true};
    s_mst.ovl = &OVL;
}

static void apply_pal(void)
{
    const pal_t *P = &PAL[s_pal];
    uk_bg(s_bg, P->bg);
    for (int i = 0; i < 2; i++) lv_obj_set_style_arc_color(s_top[i], lv_color_hex(P->arc_top), LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_l_lit, lv_color_hex(P->arc_lit), LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_l_off, lv_color_hex(P->arc_off), LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_l_off2, lv_color_hex(P->arc_off), LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_r_a, lv_color_hex(P->arc_right), LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_r_b, lv_color_hex(P->arc_right), LV_PART_MAIN);
    uk_bg(s_top_dot, P->dot);
    uk_bg(s_l_dot, P->dot);
    uk_bg(s_r_dot, P->dot);
    for (int i = 0; i < TILES; i++)
        lv_obj_set_style_line_color(s_chev[i], lv_color_hex(s_tile_rec[i] ? P->chev_rec : P->chev), 0);
    lv_obj_set_style_border_color(s_car, lv_color_hex(P->car_ring), 0);
    uk_bg(s_car, P->car_fill);
    lv_obj_invalidate(s_car);
    uk_color(s_speed, P->speed);
    uk_color(s_num, P->num);
    uk_color(s_unit, P->num);
}

static void create(lv_obj_t *p)
{
    s_junc = (junc_t){0};   // 进表盘时从当前距离起算这一段
    s_bg = uk_box(p, UK_W, UK_W, 0, 0, 0, LV_ALIGN_CENTER, 0, 0);
    map_style();
    s_map = uk_map(p, &s_mst);

    s_top[0] = mkarc(p);
    s_top[1] = mkarc(p);
    arc_span(s_top[0], 248, 265);
    arc_span(s_top[1], 275, 292);
    s_l_off = mkarc(p);
    s_l_lit = mkarc(p);
    s_l_off2 = mkarc(p);   // 没有行程时圆点上方那段（暗）
    s_r_a = mkarc(p);
    s_r_b = mkarc(p);
    s_top_dot = uk_dot(p, 6, 0xFFFFFF, LV_ALIGN_TOP_LEFT, 0, 0);
    s_l_dot = uk_dot(p, 6, 0xFFFFFF, LV_ALIGN_TOP_LEFT, 0, 0);
    s_r_dot = uk_dot(p, 6, 0xFFFFFF, LV_ALIGN_TOP_LEFT, 0, 0);

    s_lanes = lv_obj_create(p);
    lv_obj_remove_style_all(s_lanes);
    lv_obj_remove_flag(s_lanes, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_lanes, UK_W, UK_W);
    lv_obj_add_event_cb(s_lanes, lanes_draw, LV_EVENT_DRAW_MAIN, NULL);
    for (int i = 0; i < TILES; i++) {
        s_chev[i] = mkline(p, 4);
        uk_show(s_chev[i], false);
    }

    s_car = uk_box(p, CAR_D, CAR_D, LV_RADIUS_CIRCLE, 0, 0, LV_ALIGN_TOP_LEFT, CAR_X - CAR_D / 2, CAR_Y - CAR_D / 2);
    lv_obj_set_style_border_width(s_car, 3, 0);
    lv_obj_add_event_cb(s_car, car_draw, LV_EVENT_DRAW_MAIN_END, NULL);

    s_speed = txt(p, &font_cnb_16, 0xFFFFFF, 0, 232, 315);

    s_num = txt(p, &font_latob_60, 0xFFFFFF, 1, 234, 408);
    s_unit = txt(p, &font_lato_24, 0xFFFFFF, -1, 238, 401);
    s_arrow = uk_arrow(p, 66, 80, 1.8f);
    lv_obj_align(s_arrow, LV_ALIGN_TOP_LEFT, 274, 340);
    uk_arrow_style_t st = uk_arrow_default_style;
    st.round_cap = true;
    uk_arrow_set_style(s_arrow, &st);
    s_hud = uk_map_hud(p, &HUD);

    apply_pal();
}

// 车道方向位 → 小箭头朝向（0 上、-90 左、90 右、180 下）
static int lane_rot(uint8_t code)
{
    static const int16_t t[13] = {0, -90, -90, 90, 90, 180, 90, -90, 180, 0, 0, -90, 90};
    return code < 13 ? t[code] : 0;
}

static void set_lanes(const mn_lanes_t *l)
{
    int n = l->n > TILES ? TILES : l->n;
    bool same = n == s_tile_n;
    for (int i = 0; i < TILES; i++) {
        uk_show(s_chev[i], i < n);
        if (i >= n) continue;
        float deg = 270 + TILE_STEP * (i - (n - 1) / 2.0f), a = deg * PI_F / 180;
        bool rec = l->fr[i] != 0xF;
        if (rec != s_tile_rec[i]) same = false;
        s_tile_deg[i] = deg;
        s_tile_rec[i] = rec;
        // 小箭头：块中心（中半径），先按车道方向转，再跟着块转到圆周的切向
        float cx = UK_C + (TILE_RI + TILE_RO) / 2.0f * cosf(a), cy = UK_C + (TILE_RI + TILE_RO) / 2.0f * sinf(a);
        float r = (lane_rot(rec ? l->fr[i] : l->bg[i]) + deg - 270) * PI_F / 180;
        static const float c[3][2] = {{-7, 3.5f}, {0, -3.5f}, {7, 3.5f}};
        for (int k = 0; k < 3; k++) {
            float x = c[k][0], y = c[k][1];
            s_chev_pts[i][k].x = cx + x * cosf(r) - y * sinf(r);
            s_chev_pts[i][k].y = cy + x * sinf(r) + y * cosf(r);
        }
        lv_line_set_points(s_chev[i], s_chev_pts[i], 3);
    }
    s_tile_n = n;
    s_lit_n = n;
    if (!same) lv_obj_invalidate(s_lanes);   // 只在块数或推荐车道变了时重画
}

static void update(const ride_state_t *s)
{
    bool nav = s->nav_active;
    int deg = 0;
    uk_arw_t kind = nav ? uk_nav_arrow(s, &deg) : UK_ARW_NONE;

    // 地图（底图 + 导航中的路线）；没画地图时本车也不画
    uk_show(s_car, uk_map_update(s_map, s) != 0);
    uk_map_hud_set(s_hud, s);

    set_lanes(&s->lanes);

    // 顶弧：倾角（右倾为正，往右走），两段弧在圆点两侧各留 5°；没有数据时圆点停在正中、40% 透明
    float lm = s->has_lean ? 270 + LV_CLAMP(-60.0f, s->lean_deg, 60.0f) * 22 / 60 : 270;
    arc_span(s_top[0], 248, (int)lroundf(lm) - 5);
    arc_span(s_top[1], (int)lroundf(lm) + 5, 292);
    dot_at(s_top_dot, lm);
    lv_obj_set_style_bg_opa(s_top_dot, s->has_lean ? LV_OPA_COVER : LV_OPA_40, 0);

    // 左弧：行程进度（圆点上方走过的亮、下方暗）；没有行程时圆点停在正中、两侧都暗
    int done = s->map_clean ? -1 : uk_trip_permille(s);   // 清爽模式（#w）不显示行程
    float m = L_TOP - (L_TOP - L_BOT) * (done >= 0 ? done : 500) / 1000.0f;
    arc_span(s_l_off, L_BOT, (int)lroundf(m) - GAP);
    arc_span(done >= 0 ? s_l_lit : s_l_off2, (int)lroundf(m) + GAP, L_TOP);
    arc_span(done >= 0 ? s_l_off2 : s_l_lit, 0, 0);
    dot_at(s_l_dot, m);
    lv_obj_set_style_bg_opa(s_l_dot, done >= 0 ? LV_OPA_COVER : LV_OPA_40, 0);

    // 右弧：离下个路口（下端 = 刚换到这个路口，上端 = 到路口）；不在导航时圆点停在正中
    int jp = junc_permille(&s_junc, nav, s->nav_dir, s->nav_dist_m);
    m = jp >= 0 ? R_BOT + (R_TOP - R_BOT) * jp / 1000.0f : (R_BOT + R_TOP) / 2.0f;
    arc_span(s_r_a, R_TOP, (int)lroundf(m) - GAP);
    arc_span(s_r_b, (int)lroundf(m) + GAP, R_BOT);
    dot_at(s_r_dot, m);
    lv_obj_set_style_bg_opa(s_r_dot, jp >= 0 ? LV_OPA_COVER : LV_OPA_40, 0);
    if (uk_speed_ok(s)) uk_text(s_speed, "%d km/h", uk_speed(s));
    else uk_text(s_speed, "-- km/h");

    if (nav && kind != UK_ARW_ARRIVE) {
        char num[12];
        const char *unit;
        uk_dist(s->nav_dist_m, num, sizeof num, &unit);
        lv_obj_set_style_text_font(s_num, PAL[s_pal].num_font, 0);
        uk_text(s_num, "%s", num);
        uk_text(s_unit, "%s", unit);
    } else {
        lv_obj_set_style_text_font(s_num, PAL[s_pal].num_font, 0);
        uk_text(s_num, "--");
        uk_text(s_unit, "m");
    }
    uk_arrow_set(s_arrow, kind, deg, PAL[s_pal].num, PAL[s_pal].num);
    apply_pal();
}

static DIAL_BSS ride_state_t s_last;

static void update_keep(const ride_state_t *s)
{
    s_last = *s;
    update(s);
}

static void tap(int x, int y)
{
    (void)x;
    (void)y;
    s_pal = !s_pal;
    map_style();
    lv_obj_invalidate(s_map);
    lv_obj_invalidate(s_lanes);
    update(&s_last);
}

const dial_t dial_moto_wire = {"wire", create, update_keep, NULL, tap, DIAL_MAIN, &s_pal, 2};
