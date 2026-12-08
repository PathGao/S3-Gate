// 摩托 · 浅色地图导航：顶部一排车道方块、上弧和右弧、左边行程弧，
// 底部深色胶囊里放距离（「190 m」）和转向箭头。
// 按表盘本意画：
// 胶囊是左右对称、上宽下窄、上两角大圆角的倒梯形；车道块是沿屏幕圆周排列的倒梯形，两条侧边指向屏心。
// 地图：手机推来的底图和路线（uk_map.c）按本表盘配色平铺画（车头朝上，不做 3D 透视、楼块、POI、路名气泡），
// 路线是绿线蓝边，当前位置是蓝底白箭头。没有底图时地图区画成地图平均色（C_MAP）。
// 三条弧都是「条 点 条」：圆点两侧各留一段空，弧在圆点处断开，空档跟着圆点走。
// 三条弧的含义和 M04、M06、M07 统一：左弧全程进度、上弧倾角（has_lean）、右弧离下个路口的进度（junc.h），
// 没有数据（没倾角、没行程、不在导航）时圆点停在弧的正中、40% 透明，两侧弧段照样断开。
// 左弧是行程进度（MotoNav #e）：上段没走的绿（蓝边）、圆点是当前位置、下段走过的灰；没有行程时两段都灰。
// 右弧：换到一个新路口时圆点在下端，走到路口时到上端（往上 = 往前，和左弧、车头朝上的地图同向）。
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "uk.h"
#include "uk_map.h"
#include "junc.h"
#include "app.h"

#define C_MAP     0xC9CAC7   // 地图区平均色（浅灰楼块、路、地面混合）
#define C_ARC     0x889297   // 上弧、右弧
#define C_TRIP    0x7CC596   // 行程弧：没走的
#define C_TRIP_E  0x2B5FD0   // 行程弧描边（蓝）
#define C_DONE    0x646E74   // 行程弧：走过的
#define C_POS     0xA7B0B7   // 行程弧：当前位置
#define C_DOT     0x58626B   // 上弧、右弧的位置圆点
#define C_CAP     0x3C4444   // 底部胶囊
#define C_TEXT    0xE4E6E6   // 胶囊里的距离和箭头
#define C_REC     0xADCBE6   // 推荐车道
#define C_REC_B   0x6F92B8
#define C_LANE    0xE4E7E6   // 不推荐车道
#define C_LANE_B  0x30373A
#define C_CHEV    0x353C42   // 推荐车道的箭头
#define C_CHEV_N  0x1D2124   // 不推荐车道的箭头
#define C_BLOCK   0xDCDDDA   // 底图：街区（浅灰地面和楼块）
#define C_ROAD    0xFBFBFA   //       道路（白色路面）
#define C_GREEN   0xC5DDBF   //       绿地
#define C_WATER   0xA8C6E6   //       水面
#define C_CAR     0x2E7CF6   // 当前位置：蓝底白箭头

// 车在 (233, 275)，每像素 0.42 米（同 moto_darkmap：全彩帧约 zoom 17 带立体楼块，四色回退图放大约 2.5 倍画）
// 全彩帧楼块（fmt 2 的楼顶、背光楼侧类别）：浅色：楼顶近白，侧面浅灰。从手机原来的换色表迁过来（FullColor.Spec：街区色往楼顶色混、往黑混）
// 地图叠加（G5）：浅底配色；限速牌在左侧行程弧里面，巡航标签在车和底部提示卡之间
static const uk_map_ovl_t OVL = UK_OVL_LIGHT(0x8FA6BE, 0x1A1A1A);
static const uk_map_hud_t HUD = {108, 182, 229, 6, 318, 0xFFFFFF, 0x3A4446, &font_mb_28};
static const uk_map_style_t MAP = {0, 0, UK_W, UK_W, 0, UK_C, 275, 0.42f, {C_BLOCK, C_ROAD, C_GREEN, C_WATER}, C_BLOCK,
                                   C_TRIP, C_TRIP_E, 0, 9, 2, false, false,
                                   .bld_roof = 0xF0F0F0, .bld_side = 0xA7A8A6, .ovl = &OVL};
static lv_obj_t *s_map, *s_car, *s_hud;

enum {
    TILES = 8,
    TILE_RI = 150, TILE_RO = 200,  // 车道块内外半径（以屏心为圆心），中半径 175 处宽 52
    TILE_RAD = 9, TILE_BW = 2,     // 圆角、边框
    ARC_R = 222, ARC_W = 6,        // 上弧
    RARC_R = 224, RARC_W = 5,      // 右弧
    TRIP_R = 230, TRIP_W = 15,     // 行程弧（外沿、总宽含蓝边）
    TRIP_A0 = 157, TRIP_A1 = 207,  // 行程弧：起点（底）、终点（顶）
};
#define TILE_STEP 19.5f
#define TILE_HALF 8.6f

static lv_obj_t *s_lanes, *s_chev[TILES];
static float s_tile_deg[TILES];
static bool s_tile_rec[TILES];
static int s_tile_n;
static lv_point_precise_t s_chev_pts[TILES][3];
static lv_obj_t *s_trip_e, *s_trip, *s_done, *s_done2, *s_pos;
static lv_obj_t *s_arrow, *s_num, *s_unit;

// ---- 底部胶囊：上宽下窄、四角圆的多边形----
static const float CAP[][3] = {   // x, y, 圆角半径：以 x=233 左右对称，上边宽 270、往下每 134 px 每侧收 30
    {98, 346, 28}, {368, 346, 28}, {338, 480, 0}, {128, 480, 0},
};
#define CAP_N ((int)(sizeof CAP / sizeof CAP[0]))
static lv_point_precise_t s_cap[CAP_N * 9];
static int s_cap_n;

static void cap_build(void)
{
    s_cap_n = 0;
    for (int i = 0; i < CAP_N; i++) {
        float px = CAP[(i + CAP_N - 1) % CAP_N][0], py = CAP[(i + CAP_N - 1) % CAP_N][1];
        float x = CAP[i][0], y = CAP[i][1], r = CAP[i][2];
        float nx = CAP[(i + 1) % CAP_N][0], ny = CAP[(i + 1) % CAP_N][1];
        if (r <= 0) { s_cap[s_cap_n++] = (lv_point_precise_t){x, y}; continue; }
        // 圆角：两条边的单位向量，切点离顶点 r / tan(θ/2)
        float ax = px - x, ay = py - y, bx = nx - x, by = ny - y;
        float la = sqrtf(ax * ax + ay * ay), lb = sqrtf(bx * bx + by * by);
        ax /= la; ay /= la; bx /= lb; by /= lb;
        float th = acosf(ax * bx + ay * by), t = r / tanf(th / 2);
        float hx = ax + bx, hy = ay + by, hl = sqrtf(hx * hx + hy * hy);
        float cx = x + hx / hl * r / sinf(th / 2), cy = y + hy / hl * r / sinf(th / 2);
        float a0 = atan2f(y + ay * t - cy, x + ax * t - cx), a1 = atan2f(y + by * t - cy, x + bx * t - cx);
        float d = a1 - a0;
        while (d > 3.14159265f) d -= 2 * 3.14159265f;
        while (d < -3.14159265f) d += 2 * 3.14159265f;
        for (int k = 0; k <= 8; k++) {
            float a = a0 + d * k / 8;
            s_cap[s_cap_n++] = (lv_point_precise_t){cx + r * cosf(a), cy + r * sinf(a)};
        }
    }
}

// 逐行填：每行求多边形左右边界，整像素部分实填，两端各一个像素按覆盖比例半透明（抗锯齿）
static void span(lv_layer_t *L, int x1, int x2, int y, lv_opa_t opa)
{
    if (x2 < x1) return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(C_CAP);
    d.bg_opa = opa;
    lv_area_t a = {x1, y, x2, y};
    lv_draw_rect(L, &d, &a);
}

// 每行的左右边界和两端的覆盖比例（A12 查表）：形状固定，进表盘时算一次（cap_rows），以前每次重画每行都要
// 和多边形的每条边求交。136 行 × 8 字节 ≈ 1.1 KB，静态区（内部 RAM）。算法同原来逐行算的，画面不变
enum { CAP_Y0 = 330, CAP_ROWS = UK_W - CAP_Y0 };
typedef struct { int16_t il, ir; uint8_t ol, orr, on; } cap_row_t;
static cap_row_t s_cap_row[CAP_ROWS];

static void cap_rows(void)
{
    for (int y = CAP_Y0; y < UK_W; y++) {
        cap_row_t *c = &s_cap_row[y - CAP_Y0];
        float yc = y + 0.5f, xl = 1e9f, xr = -1e9f;
        for (int i = 0; i < s_cap_n; i++) {
            lv_point_precise_t p = s_cap[i], q = s_cap[(i + 1) % s_cap_n];
            if ((p.y <= yc && q.y > yc) || (q.y <= yc && p.y > yc)) {
                float x = p.x + (yc - p.y) * (q.x - p.x) / (q.y - p.y);
                if (x < xl) xl = x;
                if (x > xr) xr = x;
            }
        }
        c->on = xr >= xl;   // 这一行有没有胶囊
        if (!c->on) continue;
        c->il = (int16_t)(int)ceilf(xl);
        c->ir = (int16_t)((int)floorf(xr) - 1);
        c->ol = (uint8_t)(lv_opa_t)lroundf((c->il - xl) * 255);
        c->orr = (uint8_t)(lv_opa_t)lroundf((xr - (c->ir + 1)) * 255);
    }
}

static void cap_draw(lv_event_t *e)
{
    lv_layer_t *L = lv_event_get_layer(e);
    for (int y = CAP_Y0; y < UK_W; y++) {
        const cap_row_t *c = &s_cap_row[y - CAP_Y0];
        if (!c->on) continue;
        span(L, c->il, c->ir, y, LV_OPA_COVER);
        span(L, c->il - 1, c->il - 1, y, c->ol);
        span(L, c->ir + 1, c->ir + 1, y, c->orr);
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
    fpt_t pt[4 * 9];
    for (int i = 0; i < s_tile_n; i++) {
        bool rec = s_tile_rec[i];
        int n = tile_poly(s_tile_deg[i], TILE_HALF, TILE_RI, TILE_RO, 0, TILE_RAD, pt);
        poly_fill(L, pt, n, rec ? C_REC_B : C_LANE_B);
        n = tile_poly(s_tile_deg[i], TILE_HALF, TILE_RI, TILE_RO, TILE_BW, TILE_RAD, pt);
        poly_fill(L, pt, n, rec ? C_REC : C_LANE);
    }
}

// 上弧（倾角）、右弧（离下个路口）上的位置圆点。倾角 ±60° 对应上弧两端（270° ± 22°），右倾往右；
// 右弧 341°..375°：路口进度 0 在下端（15°）、1000 在上端（-19°），不在导航时停在 0°（和原来没数据时同一处）
#define DOT_R 6
#define DOT_GAP 4.0f    // 上弧、右弧：圆点中心到两侧弧段端点（含圆头）的角度
#define POS_GAP 5.0f    // 行程弧：同上
static lv_obj_t *s_lean_dot, *s_g_dot, *s_top[2], *s_right[2];
static junc_t s_junc;

// 弧段画在 d0..d1 度（可跨 0°），太短就藏起来
static void seg(lv_obj_t *a, float d0, float d1)
{
    int s0 = (int)lroundf(d0), len = (int)lroundf(d1) - s0;
    uk_show(a, len >= 1);
    if (len < 1) return;
    lv_arc_set_rotation(a, (s0 % 360 + 360) % 360);
    lv_arc_set_bg_angles(a, 0, len);
}

// 一条「条 点 条」：弧 a0..a1，圆点在 deg，两侧各空 gap
static void bar_dot_bar(lv_obj_t *const b[2], lv_obj_t *d, int r, float a0, float a1, float deg, float gap)
{
    seg(b[0], a0, deg - gap);
    seg(b[1], deg + gap, a1);
    float a = deg * 3.14159265f / 180;
    lv_obj_set_pos(d, (int)lroundf(UK_C + r * cosf(a)) - DOT_R, (int)lroundf(UK_C + r * sinf(a)) - DOT_R);
}

static void dots_set(const ride_state_t *s)
{
    float lean = s->has_lean ? LV_CLAMP(-60.0f, s->lean_deg, 60.0f) * 22 / 60 : 0;
    bar_dot_bar(s_top, s_lean_dot, ARC_R - ARC_W / 2, 248, 292, 270 + lean, DOT_GAP);
    lv_obj_set_style_bg_opa(s_lean_dot, s->has_lean ? LV_OPA_COVER : LV_OPA_40, 0);
    int jp = junc_permille(&s_junc, s->nav_active, s->nav_dir, s->nav_dist_m);
    float g = jp >= 0 ? 15 - 34 * jp / 1000.0f : 0;
    bar_dot_bar(s_right, s_g_dot, RARC_R - RARC_W / 2, -19, 15, g, DOT_GAP);
    lv_obj_set_style_bg_opa(s_g_dot, jp >= 0 ? LV_OPA_COVER : LV_OPA_40, 0);
}

static lv_obj_t *arc(lv_obj_t *p, int r, int w, int a0, int a1, uint32_t c, bool round)
{
    lv_obj_t *a = uk_arc(p, r, w, a0, a1 - a0, c, c);
    lv_obj_set_style_arc_rounded(a, round, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, round, LV_PART_INDICATOR);
    return a;
}

// ---- 胶囊里的一组「距离 单位 箭头」：按墨迹（不是字框）以 x=233 整体居中 ----
// 字的墨迹从字形位图量（每个字一个墨迹框），箭头的墨迹在箭头变了时画一遍到小缓冲里逐行量。
// 间距按墨迹间隔：数字→单位 GAP_U，单位（或数字）→箭头 GAP_A。
// 圆屏裁切：每个墨迹点都要在半径 UK_C - EDGE_M 的圆里、离胶囊两条斜边至少 SIDE_M。
// 放不下时先把「单位→箭头」间距从 GAP_A 往 GAP_MIN 收，收到某一档只需上移不超过 LIFT_MAX 就停，
// 整组再往上挪刚好够的整像素（不缩字）。常见的 1～3 位数 + 90° 转向不用挪；大角度箭头、掉头、
// 「12.3 km」这类长内容才会收间距、上移。
enum {
    NUM_Y = 382,              // 距离数字顶（字框）
    ARW_W = 76, ARW_H = 80,   // 箭头框
    ARW_Y = 370,
    GAP_U = 10, GAP_A = 35, GAP_MIN = 18,
    LIFT_MAX = 16,            // 上移上限：大角度箭头的墨迹顶离胶囊上边还剩约 10 px
    EDGE_M = 6, SIDE_M = 4,
    INK_A = 64,               // 墨迹：不透明度 ≥ 25%（环岛的半透明细环也算）
    GLYPHS = 12,
};
static int8_t s_row_l[ARW_H], s_row_r[ARW_H];   // 箭头每行墨迹的左右列（框内坐标，r < l 没有）
static int s_ink_l, s_ink_r = -1;              // 箭头整体墨迹左右列
static char s_lay_num[12], s_lay_unit[4];      // 上次排版的内容，没变就不重排
static int s_lay_kind = -1, s_lay_deg;

typedef struct { int x0, y0, x1, y1; } ink_box_t;   // 墨迹框（含两端），相对字框左上

// 一个字形里墨迹的最左、最右列和最上、最下行（相对字形框），没有墨迹返回 false
static bool glyph_ink(lv_font_glyph_dsc_t *g, ink_box_t *b)
{
    *b = (ink_box_t){0, 0, g->box_w - 1, g->box_h - 1};
    lv_draw_buf_t *buf = lv_draw_buf_create(g->box_w, g->box_h, LV_COLOR_FORMAT_A8, 0);
    if (!buf) return true;   // 没内存就按字形框算
    const lv_draw_buf_t *d = lv_font_get_glyph_bitmap(g, buf);
    bool any = !d;
    if (d) {
        *b = (ink_box_t){g->box_w, g->box_h, -1, -1};
        for (int y = 0; y < g->box_h; y++)
            for (int x = 0; x < g->box_w; x++)
                if (d->data[y * d->header.stride + x] >= INK_A) {
                    b->x0 = LV_MIN(b->x0, x); b->x1 = LV_MAX(b->x1, x);
                    b->y0 = LV_MIN(b->y0, y); b->y1 = LV_MAX(b->y1, y);
                    any = true;
                }
    }
    lv_font_glyph_release_draw_data(g);
    lv_draw_buf_destroy(buf);
    return any;
}

// 一行字每个字的墨迹框（相对字框左上），返回个数；*l、*r 是整行墨迹左右（右边不含）
static int text_ink(const lv_font_t *f, const char *t, ink_box_t *out, int *l, int *r)
{
    int x = 0, n = 0;
    int top = lv_font_get_line_height(f) - f->base_line;   // 基线到字框顶
    for (; *t && n < GLYPHS; t++) {
        lv_font_glyph_dsc_t g;
        ink_box_t b;
        uint32_t c = (uint8_t)*t, nx = (uint8_t)t[1];
        if (lv_font_get_glyph_dsc(f, &g, c, nx) && g.box_w > 0 && glyph_ink(&g, &b)) {
            int gx = x + g.ofs_x, gy = top - g.box_h - g.ofs_y;   // 同 LVGL 画字时字形框的左上
            out[n++] = (ink_box_t){gx + b.x0, gy + b.y0, gx + b.x1, gy + b.y1};
        }
        x += lv_font_get_glyph_width(f, c, nx);
    }
    if (n) {
        *l = out[0].x0;
        *r = out[n - 1].x1 + 1;
    }
    return n;
}

// 把箭头画到一块和箭头框一样大的缓冲里，逐行找墨迹左右列
static void arrow_ink(void)
{
    s_ink_l = 0;
    s_ink_r = -1;
    for (int y = 0; y < ARW_H; y++) { s_row_l[y] = 0; s_row_r[y] = -1; }
    lv_obj_update_layout(s_arrow);
    lv_area_t a;
    lv_obj_get_coords(s_arrow, &a);
    int w = lv_area_get_width(&a), h = lv_area_get_height(&a);
    lv_draw_buf_t *b = w == ARW_W && h == ARW_H ? lv_draw_buf_create(w, h, LV_COLOR_FORMAT_ARGB8888, 0) : NULL;
    if (!b) {   // 没内存就按整框算
        s_ink_r = ARW_W - 1;
        for (int y = 0; y < ARW_H; y++) s_row_r[y] = ARW_W - 1;
        return;
    }
    lv_draw_buf_clear(b, NULL);
    lv_layer_t layer;
    lv_layer_init(&layer);
    layer.draw_buf = b;
    layer.color_format = LV_COLOR_FORMAT_ARGB8888;
    layer.buf_area = a;
    layer._clip_area = a;
    layer.phy_clip_area = a;
    lv_draw_unit_send_event(NULL, LV_EVENT_CHILD_CREATED, &layer);
    lv_obj_redraw(&layer, s_arrow);
    if (layer.draw_task_head) {   // 同 lv_canvas_finish_layer：把这一层的绘制任务跑完
        layer.all_tasks_added = true;
        while (layer.draw_task_head) {
            lv_draw_dispatch_wait_for_request();
            if (!lv_draw_dispatch_layer(lv_obj_get_display(s_arrow), &layer)) {
                lv_draw_wait_for_finish();
                lv_draw_dispatch_request();
            }
        }
    }
    lv_draw_unit_send_event(NULL, LV_EVENT_CHILD_DELETED, &layer);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (b->data[y * b->header.stride + x * 4 + 3] >= INK_A) {
                if (s_row_r[y] < 0) s_row_l[y] = x;
                s_row_r[y] = x;
            }
    lv_draw_buf_destroy(b);
    for (int y = 0; y < ARW_H; y++)
        if (s_row_r[y] >= 0) {
            if (s_ink_r < 0 || s_row_l[y] < s_ink_l) s_ink_l = s_row_l[y];
            s_ink_r = LV_MAX(s_ink_r, s_row_r[y]);
        }
}

// 墨迹像素 (x, y) 要放进圆和胶囊，整组至少要上移多少（可以是负数）
static float lift_for(int x, int y)
{
    float dx = x + 0.5f - UK_C, r = UK_C - EDGE_M;
    if (fabsf(dx) >= r) return 1e6f;
    float need = y + 0.5f - UK_C - sqrtf(r * r - dx * dx);
    // 胶囊斜边：上边 y=346 时 x=98/368，往下每 134 px 每侧收 30
    const float k = 30.0f / 134;
    float side = LV_MIN(x - (CAP[0][0] + SIDE_M), (CAP[1][0] - SIDE_M) - (x + 1));
    return LV_MAX(need, (y - CAP[0][1]) - side / k);
}

static void group_layout(const char *num, const char *unit)
{
    ink_box_t nb[GLYPHS], ub[GLYPHS];
    int nl = 0, nr = 0, ul = 0, ur = 0;
    int nn = text_ink(&font_rm_56, num, nb, &nl, &nr);
    int un = text_ink(&font_rcb_21, unit, ub, &ul, &ur);
    bool has_a = s_ink_r >= s_ink_l;
    // 单位底边对齐数字字框底边上 1 px
    int uy = NUM_Y + lv_font_get_line_height(&font_rm_56) - 1 - lv_font_get_line_height(&font_rcb_21);

    int gap = GAP_A, lift = 0, nx = 0, ux = 0, ax = 0;
    for (;; gap--) {
        int w = nr - nl;
        if (un) w += GAP_U + ur - ul;
        if (has_a) w += gap + s_ink_r + 1 - s_ink_l;
        int x = UK_C - w / 2;   // 墨迹左边
        nx = x - nl;
        x += nr - nl;
        if (un) {
            ux = x + GAP_U - ul;
            x += GAP_U + ur - ul;
        }
        ax = x + gap - s_ink_l;
        float need = -1e6f;
        for (int i = 0; i < nn; i++)
            for (int c = 0; c < 4; c++)
                need = LV_MAX(need, lift_for(nx + (c & 1 ? nb[i].x1 : nb[i].x0), NUM_Y + (c & 2 ? nb[i].y1 : nb[i].y0)));
        for (int i = 0; i < un; i++)
            for (int c = 0; c < 4; c++)
                need = LV_MAX(need, lift_for(ux + (c & 1 ? ub[i].x1 : ub[i].x0), uy + (c & 2 ? ub[i].y1 : ub[i].y0)));
        if (has_a)
            for (int y = 0; y < ARW_H; y++)
                if (s_row_r[y] >= 0) {
                    need = LV_MAX(need, lift_for(ax + s_row_l[y], ARW_Y + y));
                    need = LV_MAX(need, lift_for(ax + s_row_r[y], ARW_Y + y));
                }
        lift = LV_MAX(0, (int)ceilf(need - 1e-3f));
        if (lift <= LIFT_MAX || !has_a || gap <= GAP_MIN) break;
    }
    lift = LV_MIN(lift, LIFT_MAX);
    lv_obj_set_pos(s_num, nx, NUM_Y - lift);
    lv_obj_set_pos(s_unit, ux, uy - lift);
    if (has_a) lv_obj_set_pos(s_arrow, ax, ARW_Y - lift);
}

static void create(lv_obj_t *p)
{
    s_junc = (junc_t){0};   // 进表盘时从当前距离起算这一段
    uk_box(p, UK_W, UK_W, 0, C_MAP, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    s_map = uk_map(p, &MAP);
    s_car = uk_map_car(p, UK_C, 275, 15, C_CAR);

    // 上弧（倾角）、右弧（离下个路口）：条 点 条，弧段跟着圆点断开（dots_set）
    for (int i = 0; i < 2; i++) {
        s_top[i] = arc(p, ARC_R, ARC_W, 248, 292, C_ARC, true);
        s_right[i] = arc(p, RARC_R, RARC_W, 341, 375, C_ARC, true);
    }

    // 左弧：行程进度（走过的灰 + 圆点 + 没走的绿蓝边）
    s_done = arc(p, TRIP_R, TRIP_W, TRIP_A0, TRIP_A1, C_DONE, true);
    s_done2 = arc(p, TRIP_R, TRIP_W, TRIP_A0, TRIP_A1, C_DONE, true);   // 没有行程时圆点上方那段灰
    s_trip_e = arc(p, TRIP_R, TRIP_W, TRIP_A0, TRIP_A1, C_TRIP_E, true);
    s_trip = arc(p, TRIP_R - 2, TRIP_W - 4, TRIP_A0, TRIP_A1, C_TRIP, true);
    s_pos = uk_dot(p, 7, C_POS, LV_ALIGN_TOP_LEFT, 0, 0);
    s_lean_dot = uk_dot(p, DOT_R, C_DOT, LV_ALIGN_TOP_LEFT, 0, 0);
    s_g_dot = uk_dot(p, DOT_R, C_DOT, LV_ALIGN_TOP_LEFT, 0, 0);

    // 车道方块
    s_lanes = lv_obj_create(p);
    lv_obj_remove_style_all(s_lanes);
    lv_obj_remove_flag(s_lanes, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_lanes, UK_W, UK_W);
    lv_obj_add_event_cb(s_lanes, lanes_draw, LV_EVENT_DRAW_MAIN, NULL);
    for (int i = 0; i < TILES; i++) {
        lv_obj_t *l = lv_line_create(p);
        lv_obj_set_style_line_width(l, 3, 0);
        lv_obj_set_style_line_rounded(l, true, 0);
        s_chev[i] = l;
        uk_show(l, false);
    }

    // 底部胶囊
    cap_build();
    cap_rows();
    lv_obj_t *cap = lv_obj_create(p);
    lv_obj_remove_style_all(cap);
    lv_obj_remove_flag(cap, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(cap, UK_W, UK_W);
    lv_obj_add_event_cb(cap, cap_draw, LV_EVENT_DRAW_MAIN, NULL);

    s_num = uk_label(p, &font_rm_56, C_TEXT, LV_ALIGN_TOP_LEFT, 0, NUM_Y);
    s_unit = uk_label(p, &font_rcb_21, C_TEXT, LV_ALIGN_TOP_LEFT, 0, 0);

    s_arrow = uk_arrow(p, ARW_W, ARW_H, 1.0f);
    lv_obj_align(s_arrow, LV_ALIGN_TOP_LEFT, 0, ARW_Y);
    uk_arrow_style_t st = uk_arrow_default_style;
    st.round_cap = true;
    uk_arrow_set_style(s_arrow, &st);
    s_lay_kind = -1;   // 新建的对象还没排过版
    s_hud = uk_map_hud(p, &HUD);
}

// 车道方向码 → 小箭头朝向（0 上、-90 左、90 右、180 下），同 moto_wire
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
        lv_obj_set_style_line_color(s_chev[i], lv_color_hex(rec ? C_CHEV : C_CHEV_N), 0);
    }
    s_tile_n = n;
    if (!same) lv_obj_invalidate(s_lanes);
}

static void update(const ride_state_t *s)
{
    bool nav = s->nav_active;
    dots_set(s);
    uk_show(s_car, uk_map_update(s_map, s) != 0);

    uk_map_hud_set(s_hud, s);
    int pm = nav && !s->map_clean ? uk_trip_permille(s) : -1;   // 清爽模式（#w）不显示行程
    // 没有行程：圆点停在正中、40% 透明，两侧都是灰
    float d = TRIP_A0 + (TRIP_A1 - TRIP_A0) * (pm >= 0 ? pm : 500) / 1000.0f, a = d * 3.14159265f / 180;
    float rr = TRIP_R - TRIP_W / 2.0f;
    seg(s_done, TRIP_A0, d - POS_GAP);
    if (pm >= 0) {
        seg(s_trip_e, d + POS_GAP, TRIP_A1);
        seg(s_trip, d + POS_GAP, TRIP_A1);
        uk_show(s_done2, false);
    } else {
        seg(s_done2, d + POS_GAP, TRIP_A1);
        uk_show(s_trip_e, false);
        uk_show(s_trip, false);
    }
    lv_obj_set_style_bg_opa(s_pos, pm >= 0 ? LV_OPA_COVER : LV_OPA_40, 0);
    lv_obj_set_pos(s_pos, (int)lroundf(UK_C + rr * cosf(a)) - 7, (int)lroundf(UK_C + rr * sinf(a)) - 7);

    set_lanes(nav ? &s->lanes : &(mn_lanes_t){0});

    int deg = 0;
    uk_arw_t kind = nav ? uk_nav_arrow(s, &deg) : UK_ARW_NONE;
    uk_arrow_set(s_arrow, kind, deg, C_TEXT, C_TEXT);

    const char *num = "--", *unit = "";
    char buf[12];
    if (nav && s->nav_dir != 'A') {
        uk_dist(s->nav_dist_m, buf, sizeof buf, &unit);
        num = buf;
    }
    uk_text(s_num, "%s", num);
    uk_text(s_unit, "%s", unit);
    // 内容（数字、单位、箭头）变了才重排：箭头变了先重新量它的墨迹
    if ((int)kind != s_lay_kind || deg != s_lay_deg || strcmp(num, s_lay_num) || strcmp(unit, s_lay_unit)) {
        if ((int)kind != s_lay_kind || deg != s_lay_deg) arrow_ink();
        s_lay_kind = kind;
        s_lay_deg = deg;
        snprintf(s_lay_num, sizeof s_lay_num, "%.*s", (int)sizeof s_lay_num - 1, num);
        snprintf(s_lay_unit, sizeof s_lay_unit, "%.*s", (int)sizeof s_lay_unit - 1, unit);
        group_layout(num, unit);
    }
}

const dial_t dial_moto_lightmap = {"lightmap", create, update, NULL, NULL, DIAL_MAIN};
