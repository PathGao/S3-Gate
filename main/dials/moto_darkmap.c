// 摩托 · 暗色地图导航：顶部一排车道方块、上弧和右弧、左边行程弧，
// 左下绿色转向箭头、距离（「190米」）和路名。车道块按表盘本意画成沿屏幕圆周排列的圆角倒梯形（侧边指向屏心）。
// 地图：手机推来的底图和路线（uk_map.c）按本表盘配色平铺画（车头朝上，不做 3D 透视、楼块、POI、路名气泡），
// 路线是绿线蓝边，当前位置是蓝底白箭头。没有底图时整块地图区画成地图平均色（C_MAP）。
// 底部加一层压暗的渐变（文字底），盖在地图上。
// 三条弧的含义和 M05、M06、M07 统一：左弧全程进度、上弧倾角（has_lean）、右弧离下个路口的进度（junc.h）。
// 上弧、右弧照 M05 是「条 点 条」：圆点两侧弧段跟着圆点断开（上弧各空 5°、右弧各空 4°，圆点在正中时和原来的缺口一样）。
// 没有数据（没倾角、没行程、不在导航）时三个圆点都停在弧的正中、40% 透明。
// 左弧是行程进度（MotoNav #e）：没走的绿、走过的灰、当前位置圆点；没有行程时灰色底弧加正中半透明圆点。
// 右弧：换到一个新路口时圆点在下端，走到路口时到上端（往上 = 往前，和左弧、车头朝上的地图同向）。
#include <math.h>
#include <string.h>
#include "uk.h"
#include "uk_map.h"
#include "junc.h"
#include "app.h"

#define C_MAP     0x2A3542   // 地图区平均色（楼块、路、地面混合）
#define C_SHADE   0x10161B   // 底部压暗
#define C_ARC     0x84909A   // 上弧、右弧
#define C_TRIP    0x52C98E   // 行程弧：没走的
#define C_TRIP_E  0x2C6ECF   // 行程弧描边（蓝）
#define C_DONE    0x5C636B   // 行程弧：走过的
#define C_POS     0x474D55   // 行程弧：当前位置
#define C_ARROW   0x41DCA2
#define C_TEXT    0xF2F4F4
#define C_REC_L   0xA5DCFC   // 推荐车道：左端浅蓝
#define C_REC_R   0xA9F6DE   //           右端薄荷绿
#define C_LANE    0x333D49   // 不推荐车道
#define C_LANE_B  0x5E6874
#define C_CHEV    0x1C2A34   // 推荐车道的箭头
#define C_CHEV_N  0xD8D0D2   // 不推荐车道的箭头
#define C_ROAD    0x4E5B6C   // 底图：道路（灰蓝路面）
#define C_GREEN   0x2B4739   //       绿地
#define C_WATER   0x1C3552   //       水面
#define C_CAR     0x2E7CF6   // 当前位置：蓝底白箭头

// 车在 (233, 275)，每像素 0.42 米（高德约 zoom 17，全彩帧倾斜 45° 能画出立体楼块，屏幕上沿正前方约 240 m）。
// 四色回退图还是手机那张 1.03 m/px 的底图，放大约 2.5 倍画，车到圆边俯视约 115 m
// 全彩帧楼块（fmt 2 的楼顶、背光楼侧类别）：暗色：楼顶 #384656 一带的深蓝灰，侧面更暗。从手机原来的换色表迁过来（FullColor.Spec：街区色往楼顶色混、往黑混）
// 地图叠加（G5）：深底配色；限速牌在左侧行程弧里面，巡航标签在车和底部提示之间
static const uk_map_ovl_t OVL = UK_OVL_DARK(0x3A4A5C, 0xF2F2F2);
static const uk_map_hud_t HUD = {108, 182, 229, 6, 318, 0xFFFFFF, 0x24344A, &font_mb_28};
static const uk_map_style_t MAP = {0, 0, UK_W, UK_W, 0, UK_C, 275, 0.42f, {C_MAP, C_ROAD, C_GREEN, C_WATER}, C_MAP,
                                   C_TRIP, C_TRIP_E, 0, 9, 2, false, false,
                                   .bld_roof = 0x384556, .bld_side = 0x192028, .ovl = &OVL};
static lv_obj_t *s_map, *s_car, *s_hud;

enum {
    TILES = 8,
    TILE_RI = 152, TILE_RO = 200,  // 车道块内外半径（以屏心为圆心），中半径 176 处宽 49
    TILE_RAD = 9, TILE_BW = 2,     // 圆角、不推荐车道的边框
    ARC_R = 230, ARC_W = 6,        // 上弧
    RARC_R = 229, RARC_W = 5,      // 右弧
    TRIP_R = 233, TRIP_W = 16,     // 行程弧（外沿、总宽含蓝边）
    TRIP_A0 = 157, TRIP_A1 = 207,  // 行程弧：起点（底）、终点（顶）
};
#define TILE_STEP 17.5f
#define TILE_HALF 8.0f

static lv_obj_t *s_lanes, *s_chev[TILES];
static float s_tile_deg[TILES];
static uint8_t s_tile_kind[TILES];   // 0 不推荐、1 推荐（薄荷）、2 第一块推荐（浅蓝到薄荷）
static int s_tile_n;
static lv_point_precise_t s_chev_pts[TILES][3];
static lv_obj_t *s_trip_e, *s_trip, *s_done, *s_pos;
static lv_obj_t *s_arrow, *s_dist, *s_road;
static lv_font_t s_fdist;   // 思源黑体粗 38（只有数字），缺的字（米、公里、.、-）退到 cnb_32

// 上弧（倾角）、右弧（离下个路口）上的位置圆点。倾角 ±60° 对应上弧两端（270° ± 22°），右倾往右；
// 右弧 341°..375°：路口进度 0 在下端（15°）、1000 在上端（-19°），不在导航时停在 0°（原来两段弧中间的缺口）
#define DOT_R 6
static lv_obj_t *s_lean_dot, *s_g_dot, *s_top[2], *s_right[2];
static junc_t s_junc;

static void dot_at(lv_obj_t *d, int r, float deg)
{
    float a = deg * 3.14159265f / 180;
    lv_obj_set_pos(d, (int)lroundf(UK_C + r * cosf(a)) - DOT_R, (int)lroundf(UK_C + r * sinf(a)) - DOT_R);
}

// 弧段画在 d0..d1 度（可跨 0°），太短就藏起来（同 moto_lightmap）
static void seg(lv_obj_t *a, float d0, float d1)
{
    int s0 = (int)lroundf(d0), len = (int)lroundf(d1) - s0;
    uk_show(a, len >= 1);
    if (len < 1) return;
    lv_arc_set_rotation(a, (s0 % 360 + 360) % 360);
    lv_arc_set_bg_angles(a, 0, len);
}

// 一条「条 点 条」：弧 a0..a1，圆点在 deg，两侧各空 gap；on = false 时圆点 40% 透明
static void bar_dot_bar(lv_obj_t *const b[2], lv_obj_t *d, int r, float a0, float a1, float deg, float gap, bool on)
{
    seg(b[0], a0, deg - gap);
    seg(b[1], deg + gap, a1);
    dot_at(d, r, deg);
    lv_obj_set_style_bg_opa(d, on ? LV_OPA_COVER : LV_OPA_40, 0);
}

static void dots_set(const ride_state_t *s)
{
    float lean = s->has_lean ? LV_CLAMP(-60.0f, s->lean_deg, 60.0f) * 22 / 60 : 0;
    bar_dot_bar(s_top, s_lean_dot, ARC_R - ARC_W / 2, 248, 292, 270 + lean, 5, s->has_lean);
    int jp = junc_permille(&s_junc, s->nav_active, s->nav_dir, s->nav_dist_m);
    float g = jp >= 0 ? 15 - 34 * jp / 1000.0f : 0;
    bar_dot_bar(s_right, s_g_dot, RARC_R - RARC_W / 2, -19, 15, g, 4, jp >= 0);
}

// ---- 车道块：沿圆周排列的圆角倒梯形（外边长、内边短，两条侧边沿半径指向屏心），同 moto_lightmap ----
// 逐行扫描填充，每行竖向 4 次采样，边缘像素按覆盖比例半透明（抗锯齿）
typedef struct { float x, y; } fpt_t;
#define PI_F 3.14159265f

// 凸多边形每条边平移 d（正为向内、负为向外），相邻两条平移后的边求交点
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

// 填色：c0 → c1 沿 x 从 gx0 到 gx1 横向渐变（c0 == c1 为纯色），每 4 px 一段
typedef struct { uint32_t c0, c1; float gx0, gx1; lv_opa_t opa; } fill_t;

static void px_run(lv_layer_t *L, int x1, int x2, int y, const fill_t *f, lv_opa_t opa)
{
    opa = (lv_opa_t)(opa * f->opa / 255);
    if (x2 < x1 || opa < 4) return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_opa = opa;
    for (int x = x1; x <= x2; x += 4) {
        int xe = LV_MIN(x + 3, x2);
        float t = f->c0 == f->c1 ? 0 : LV_CLAMP(0.0f, ((x + xe) / 2.0f + 0.5f - f->gx0) / (f->gx1 - f->gx0), 1.0f);
        d.bg_color = lv_color_mix(lv_color_hex(f->c1), lv_color_hex(f->c0), (uint8_t)lroundf(t * 255));
        lv_area_t a = {x, y, xe, y};
        lv_draw_rect(L, &d, &a);
    }
}

static void poly_fill(lv_layer_t *L, const fpt_t *p, int n, const fill_t *f)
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
        px_run(L, fa, fb, y, f, LV_OPA_COVER);
        for (int x = (int)floorf(lo); x <= (int)ceilf(hi) - 1; x++) {
            if (x >= fa && x <= fb) continue;
            float cov = 0;
            for (int s = 0; s < 4; s++) {
                float l = LV_MAX((float)x, xl[s]), r = LV_MIN((float)x + 1, xr[s]);
                if (r > l) cov += r - l;
            }
            px_run(L, x, x, y, f, (lv_opa_t)lroundf(cov / 4 * 255));
        }
    }
}

// 一块车道块的轮廓：中心角 deg（270 = 正上），半张角 half，内外半径，边平移 inset（负为外扩），圆角 rad
static int tile_poly(float deg, float inset, fpt_t *o)
{
    float a0 = (deg - TILE_HALF) * PI_F / 180, a1 = (deg + TILE_HALF) * PI_F / 180;
    fpt_t v[4] = {
        {UK_C + TILE_RO * cosf(a0), UK_C + TILE_RO * sinf(a0)}, {UK_C + TILE_RO * cosf(a1), UK_C + TILE_RO * sinf(a1)},
        {UK_C + TILE_RI * cosf(a1), UK_C + TILE_RI * sinf(a1)}, {UK_C + TILE_RI * cosf(a0), UK_C + TILE_RI * sinf(a0)},
    }, w[4];
    poly_inset(v, 4, inset, w);
    return poly_round(w, 4, LV_MAX(TILE_RAD - inset, 1.0f), o);
}

// 推荐：浅蓝到薄荷绿、外发光（薄荷色由内往外淡出 7 px）、无描边；不推荐：深灰底、灰描边
static void lanes_draw(lv_event_t *e)
{
    lv_layer_t *L = lv_event_get_layer(e);
    fpt_t pt[4 * 9];
    for (int i = 0; i < s_tile_n; i++)   // 先画所有发光，块本身后画，发光不会压到相邻块
        for (int g = 7; g >= 1 && s_tile_kind[i]; g--) {
            int n = tile_poly(s_tile_deg[i], -(float)g, pt);
            poly_fill(L, pt, n, &(fill_t){C_REC_R, C_REC_R, 0, 1, 20});
        }
    for (int i = 0; i < s_tile_n; i++) {
        float deg = s_tile_deg[i];
        int n;
        if (s_tile_kind[i]) {
            float cx = UK_C + (TILE_RI + TILE_RO) / 2.0f * cosf(deg * PI_F / 180);
            n = tile_poly(deg, 0, pt);
            poly_fill(L, pt, n, &(fill_t){s_tile_kind[i] == 2 ? C_REC_L : C_REC_R, C_REC_R, cx - 25, cx + 25, LV_OPA_COVER});
        } else {
            n = tile_poly(deg, 0, pt);
            poly_fill(L, pt, n, &(fill_t){C_LANE_B, C_LANE_B, 0, 1, LV_OPA_COVER});
            n = tile_poly(deg, TILE_BW, pt);
            poly_fill(L, pt, n, &(fill_t){C_LANE, C_LANE, 0, 1, LV_OPA_COVER});
        }
    }
}

static lv_obj_t *arc(lv_obj_t *p, int r, int w, int a0, int a1, uint32_t c, bool round)
{
    lv_obj_t *a = uk_arc(p, r, w, a0, a1 - a0, c, c);
    lv_obj_set_style_arc_rounded(a, round, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, round, LV_PART_INDICATOR);
    return a;
}

// ---- 底部两行（箭头 + 距离一行、路名一行）的圆屏裁切，做法同 moto_lightmap ----
// 每个墨迹点都要在半径 UK_C - EDGE_M 的圆里。箭头的墨迹画到小缓冲里逐行量，路名图（手机渲染的 A8）逐行逐列量，
// 距离按字框算（偏保守）。放不下时按顺序：整组（箭头、距离、路名）往左挪，最多挪到墨迹整体以 x=233 居中；
// 还不够就整组上移，最多 LIFT_MAX；再不够就在路名末尾按字截断、加「…」（font_cn_24 里有 U+2026）。
// 字号不变（路名一直是 110%）。内容（路名图、距离、箭头）变了才重排。
enum {
    ARW_X = 134, ARW_Y = 348, ARW_W = 60, ARW_H = 76,   // 转向箭头框
    DIST_X = 212, DIST_Y = 347,                         // 距离字框左上
    ROAD_X = 210, ROAD_Y = 396, ROAD_SC = 282,          // 路名图左上、缩放（282/256 ≈ 110%）
    ROAD_HMAX = 128, ROAD_WMAX = 512, CUTS = 32,
    EDGE_M = 6, LIFT_MAX = 8, ELL_GAP = 3,
    INK_A = 64,   // 墨迹：不透明度 ≥ 25%
};
#define ROAD_S (ROAD_SC / 256.0f)
static lv_obj_t *s_clip, *s_ell;
static int8_t s_row_l[ARW_H], s_row_r[ARW_H];   // 箭头每行墨迹左右列（框内坐标，r < l 没有）
static bool s_arw_ink;
static int s_lay_kind = -1, s_lay_deg, s_lay_seq = -1;
static bool s_lay_img;
static char s_lay_dist[16];
static int s_ell_x0, s_ell_x1, s_ell_y0, s_ell_y1;   // 「…」的墨迹框（相对字框左上），x1 < x0 没有

static void arrow_ink(void)
{
    s_arw_ink = false;
    for (int y = 0; y < ARW_H; y++) { s_row_l[y] = 0; s_row_r[y] = -1; }
    lv_obj_update_layout(s_arrow);
    lv_area_t a;
    lv_obj_get_coords(s_arrow, &a);
    int w = lv_area_get_width(&a), h = lv_area_get_height(&a);
    lv_draw_buf_t *b = w == ARW_W && h == ARW_H ? lv_draw_buf_create(w, h, LV_COLOR_FORMAT_ARGB8888, 0) : NULL;
    if (!b) {   // 没内存就按整框算
        for (int y = 0; y < ARW_H; y++) s_row_r[y] = ARW_W - 1;
        s_arw_ink = true;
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
                s_arw_ink = true;
            }
    lv_draw_buf_destroy(b);
}

// 「…」字形的墨迹框
static void ell_ink(void)
{
    s_ell_x0 = 0; s_ell_x1 = -1;
    lv_font_glyph_dsc_t g;
    const lv_font_t *f = &font_cn_24;
    if (!lv_font_get_glyph_dsc(f, &g, 0x2026, 0) || g.box_w <= 0) return;
    lv_draw_buf_t *buf = lv_draw_buf_create(g.box_w, g.box_h, LV_COLOR_FORMAT_A8, 0);
    if (!buf) return;
    const lv_draw_buf_t *d = lv_font_get_glyph_bitmap(&g, buf);
    int gx = g.ofs_x, gy = lv_font_get_line_height(f) - f->base_line - g.box_h - g.ofs_y;   // 同 LVGL 画字
    s_ell_x0 = s_ell_y0 = 1 << 14;
    s_ell_x1 = s_ell_y1 = -1;
    for (int y = 0; d && y < g.box_h; y++)
        for (int x = 0; x < g.box_w; x++)
            if (d->data[y * d->header.stride + x] >= INK_A) {
                s_ell_x0 = LV_MIN(s_ell_x0, gx + x); s_ell_x1 = LV_MAX(s_ell_x1, gx + x);
                s_ell_y0 = LV_MIN(s_ell_y0, gy + y); s_ell_y1 = LV_MAX(s_ell_y1, gy + y);
            }
    lv_font_glyph_release_draw_data(&g);
    lv_draw_buf_destroy(buf);
}

// 墨迹像素 (x, y) 要放进圆里，整组至少要上移多少（可以是负数）
static float lift_for(float x0, float x1, float y)
{
    float r = UK_C - EDGE_M, need = -1e6f;
    for (int k = 0; k < 2; k++) {
        float dx = (k ? x1 : x0) - UK_C;
        if (fabsf(dx) >= r) return 1e6f;
        need = LV_MAX(need, y - UK_C - sqrtf(r * r - dx * dx));
    }
    return need;
}

typedef struct {
    const lv_image_dsc_t *img;   // 路名图，NULL 没有
    int rl[ROAD_HMAX], rr[ROAD_HMAX];   // 截到 cut 列后每行墨迹左右列（rr < rl 没有）
    int cut, full, t, b;   // 保留的列数、整图墨迹右边（不含）、墨迹上下行
    int dist_w, dist_h;
} lay_t;

// 偏移 (dx, -lift) 时，整组需要再上移多少才能都在圆里
static float group_need(const lay_t *L, int dx)
{
    float need = -1e6f;
    for (int y = 0; s_arw_ink && y < ARW_H; y++)
        if (s_row_r[y] >= 0)
            need = LV_MAX(need, lift_for(ARW_X + dx + s_row_l[y], ARW_X + dx + s_row_r[y] + 1, ARW_Y + y + 1));
    if (L->dist_w > 0)
        for (int c = 0; c < 2; c++)
            need = LV_MAX(need, lift_for(DIST_X + dx, DIST_X + dx + L->dist_w, DIST_Y + (c ? L->dist_h : 0)));
    if (L->img) {
        int h = LV_MIN((int)L->img->header.h, ROAD_HMAX);
        for (int y = 0; y < h; y++)
            if (L->rr[y] >= L->rl[y])
                need = LV_MAX(need, lift_for(ROAD_X + dx + L->rl[y] * ROAD_S, ROAD_X + dx + (L->rr[y] + 1) * ROAD_S,
                                             ROAD_Y + (y + 1) * ROAD_S));
        if (L->cut < L->full && s_ell_x1 >= s_ell_x0) {
            float ex = ROAD_X + dx + L->cut * ROAD_S + ELL_GAP - s_ell_x0;
            float ey = ROAD_Y + (L->t + L->b + 1) / 2.0f * ROAD_S - (s_ell_y0 + s_ell_y1 + 1) / 2.0f;
            need = LV_MAX(need, lift_for(ex + s_ell_x0, ex + s_ell_x1 + 1, ey + s_ell_y1 + 1));
        }
    }
    return need;
}

// 整组墨迹左右（dx = 0 时）
static void group_span(const lay_t *L, float *l, float *r)
{
    *l = 1e6f; *r = -1e6f;
    for (int y = 0; s_arw_ink && y < ARW_H; y++)
        if (s_row_r[y] >= 0) { *l = LV_MIN(*l, ARW_X + s_row_l[y]); *r = LV_MAX(*r, ARW_X + s_row_r[y] + 1); }
    if (L->dist_w > 0) { *l = LV_MIN(*l, DIST_X); *r = LV_MAX(*r, DIST_X + L->dist_w); }
    if (L->img) {
        int h = LV_MIN((int)L->img->header.h, ROAD_HMAX);
        for (int y = 0; y < h; y++)
            if (L->rr[y] >= L->rl[y]) {
                *l = LV_MIN(*l, ROAD_X + L->rl[y] * ROAD_S);
                *r = LV_MAX(*r, ROAD_X + (L->rr[y] + 1) * ROAD_S);
            }
        if (L->cut < L->full) *r = LV_MAX(*r, ROAD_X + L->cut * ROAD_S + ELL_GAP + s_ell_x1 - s_ell_x0 + 1);
    }
}

static bool road_px(const lv_image_dsc_t *d, int x, int y)
{
    return d->data[y * d->header.stride + x] >= INK_A;
}

// 截断位置：按墨迹列分出的块，窄块（偏旁、半角字）和后面的块合起来不超过一个字宽就当一个字，
// 每个字的右边（不含）是一个可截的位置，从长到短
static int road_cuts(const lv_image_dsc_t *d, int *cuts, int *t, int *b)
{
    int w = LV_MIN((int)d->header.w, ROAD_WMAX), h = LV_MIN((int)d->header.h, ROAD_HMAX);
    static uint8_t col[ROAD_WMAX];
    *t = h; *b = -1;
    for (int x = 0; x < w; x++) {
        col[x] = 0;
        for (int y = 0; y < h; y++)
            if (road_px(d, x, y)) { col[x] = 1; *t = LV_MIN(*t, y); *b = LV_MAX(*b, y); }
    }
    int em = *b >= *t ? (*b - *t + 1) * 115 / 100 : 1;   // 一个字宽约等于汉字墨迹高
    int n = 0, cs = -1, ce = -1;   // 当前字的左右（含）
    for (int x = 0; x < w;) {
        if (!col[x]) { x++; continue; }
        int bs = x;
        while (x < w && col[x]) x++;
        if (cs >= 0 && x - cs > em) {   // 加上这一块就超过一个字宽：前面那个字结束
            if (n < CUTS) cuts[n++] = ce + 1;
            cs = -1;
        }
        if (cs < 0) cs = bs;
        ce = x - 1;
    }
    if (cs >= 0 && n < CUTS) cuts[n++] = ce + 1;
    // 倒序：最长的在前
    for (int i = 0; i < n / 2; i++) { int k = cuts[i]; cuts[i] = cuts[n - 1 - i]; cuts[n - 1 - i] = k; }
    return n;
}

static void road_rows(lay_t *L)
{
    int h = LV_MIN((int)L->img->header.h, ROAD_HMAX), w = LV_MIN(L->cut, ROAD_WMAX);
    for (int y = 0; y < h; y++) {
        L->rl[y] = 0; L->rr[y] = -1;
        for (int x = 0; x < w; x++)
            if (road_px(L->img, x, y)) {
                if (L->rr[y] < 0) L->rl[y] = x;
                L->rr[y] = x;
            }
    }
}

static void group_layout(bool has_img, const char *dist)
{
    static lay_t L;
    lv_point_t sz;
    lv_text_get_size(&sz, dist, &s_fdist, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    L.dist_w = sz.x;
    L.dist_h = sz.y;
    L.img = has_img ? lv_image_get_src(s_road) : NULL;
    if (L.img && (!L.img->data || L.img->header.cf != LV_COLOR_FORMAT_A8)) L.img = NULL;
    int cuts[CUTS], nc = 1;
    L.full = L.cut = 0;
    L.t = L.b = 0;
    if (L.img) {
        nc = road_cuts(L.img, cuts, &L.t, &L.b);
        if (nc == 0) L.img = NULL, nc = 1;
        else L.full = cuts[0];
    }
    int dx = 0, lift = 0;
    for (int i = 0; i < nc; i++) {
        if (L.img) {
            L.cut = cuts[i];
            road_rows(&L);
        }
        float l, r;
        group_span(&L, &l, &r);
        int dxc = (int)lroundf(UK_C - (l + r) / 2), step = dxc < 0 ? -1 : 1;
        bool ok = false;
        for (dx = 0;; dx += step) {
            if (group_need(&L, dx) <= 0) { lift = 0; ok = true; break; }
            if (dx == dxc) break;
        }
        if (!ok) {
            float n = group_need(&L, dxc);
            lift = LV_MAX(0, (int)ceilf(n - 1e-3f));
            ok = lift <= LIFT_MAX;
        }
        if (ok || i == nc - 1) break;
    }
    lift = LV_MIN(lift, LIFT_MAX);
    lv_obj_set_pos(s_arrow, ARW_X + dx, ARW_Y - lift);
    lv_obj_set_pos(s_dist, DIST_X + dx, DIST_Y - lift);
    bool cut = L.img && L.cut < L.full;
    uk_show(s_ell, cut && s_ell_x1 >= s_ell_x0);
    if (!L.img) return;
    int ih = L.img->header.h;
    lv_obj_set_pos(s_clip, ROAD_X + dx, ROAD_Y - lift);
    lv_obj_set_size(s_clip, cut ? (int)floorf(L.cut * ROAD_S) : (int)ceilf(L.img->header.w * ROAD_S) + 2,
                    (int)ceilf(ih * ROAD_S) + 2);
    lv_obj_set_pos(s_road, 0, 0);
    if (cut)
        lv_obj_set_pos(s_ell, (int)lroundf(ROAD_X + dx + L.cut * ROAD_S + ELL_GAP - s_ell_x0),
                       (int)lroundf(ROAD_Y - lift + (L.t + L.b + 1) / 2.0f * ROAD_S - (s_ell_y0 + s_ell_y1 + 1) / 2.0f));
}

static void create(lv_obj_t *p)
{
    s_junc = (junc_t){0};   // 进表盘时从当前距离起算这一段
    uk_box(p, UK_W, UK_W, 0, C_MAP, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    s_map = uk_map(p, &MAP);
    s_car = uk_map_car(p, UK_C, 275, 15, C_CAR);
    // 底部文字底：往下压暗（透明到 C_SHADE，没有底图时和原来 C_MAP→C_SHADE 的渐变一样）
    lv_obj_t *sh = uk_box(p, UK_W, UK_W - 290, 0, C_SHADE, 0, LV_ALIGN_TOP_LEFT, 0, 290);
    lv_obj_set_style_bg_grad_color(sh, lv_color_hex(C_SHADE), 0);
    lv_obj_set_style_bg_grad_dir(sh, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_opa(sh, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_grad_opa(sh, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_main_stop(sh, 0, 0);
    lv_obj_set_style_bg_grad_stop(sh, 150, 0);

    // 上弧（倾角）、右弧（离下个路口）：条 点 条，弧段跟着圆点断开（dots_set）
    for (int i = 0; i < 2; i++) {
        s_top[i] = arc(p, ARC_R, ARC_W, 248, 292, C_ARC, true);
        s_right[i] = arc(p, RARC_R, RARC_W, 341, 375, C_ARC, true);
    }

    // 左弧：行程进度
    s_trip_e = arc(p, TRIP_R, TRIP_W, TRIP_A0, TRIP_A1, C_TRIP_E, true);
    s_trip = arc(p, TRIP_R - 3, TRIP_W - 6, TRIP_A0, TRIP_A1, C_TRIP, true);
    s_done = uk_arc(p, TRIP_R, TRIP_W, TRIP_A0, TRIP_A1 - TRIP_A0, 0, C_DONE);
    lv_obj_set_style_arc_rounded(s_done, true, LV_PART_INDICATOR);
    s_pos = uk_dot(p, 7, C_POS, LV_ALIGN_TOP_LEFT, 0, 0);
    s_lean_dot = uk_dot(p, DOT_R, C_TEXT, LV_ALIGN_TOP_LEFT, 0, 0);
    s_g_dot = uk_dot(p, DOT_R, C_TEXT, LV_ALIGN_TOP_LEFT, 0, 0);

    // 车道块（自绘）和块上的小箭头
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

    // 转向箭头
    s_arrow = uk_arrow(p, ARW_W, ARW_H, 1.0f);
    lv_obj_align(s_arrow, LV_ALIGN_TOP_LEFT, ARW_X, ARW_Y);
    uk_arrow_style_t st = uk_arrow_default_style;
    st.round_cap = true;
    uk_arrow_set_style(s_arrow, &st);

    // 距离、路名
    s_fdist = font_nsb_38;
    s_fdist.fallback = &font_cnb_32;
    s_dist = uk_label(p, &s_fdist, C_TEXT, LV_ALIGN_TOP_LEFT, DIST_X, DIST_Y);
    // 路名图放进一个裁切框：截断时框只留前面几个字，后面接「…」
    s_clip = lv_obj_create(p);
    lv_obj_remove_style_all(s_clip);
    lv_obj_remove_flag(s_clip, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(s_clip, ROAD_X, ROAD_Y);
    s_road = uk_timg(s_clip, 0, 0, 255);
    s_ell = uk_label(p, &font_cn_24, 0xFFFFFF, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_label_set_text(s_ell, "\xE2\x80\xA6");   // …
    uk_show(s_ell, false);
    ell_ink();
    s_lay_kind = -1;
    s_lay_seq = -1;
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
    int first_rec = -1;
    for (int i = 0; i < n; i++)
        if (l->fr[i] != 0xF) { first_rec = i; break; }
    bool same = n == s_tile_n;
    for (int i = 0; i < TILES; i++) {
        uk_show(s_chev[i], i < n);
        if (i >= n) continue;
        float deg = 270 + TILE_STEP * (i - (n - 1) / 2.0f), a = deg * PI_F / 180;
        bool rec = l->fr[i] != 0xF;
        uint8_t kind = rec ? (i == first_rec ? 2 : 1) : 0;
        if (kind != s_tile_kind[i]) same = false;
        s_tile_deg[i] = deg;
        s_tile_kind[i] = kind;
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

    // 行程弧
    uk_map_hud_set(s_hud, s);
    int pm = nav && !s->map_clean ? uk_trip_permille(s) : -1;   // 清爽模式（#w）不显示行程
    uk_show(s_trip_e, pm >= 0);
    uk_show(s_trip, pm >= 0);
    lv_obj_set_style_bg_opa(s_pos, pm >= 0 ? LV_OPA_COVER : LV_OPA_40, 0);
    uk_arc_set(s_done, pm >= 0 ? pm : 1000);
    {   // 没有行程时圆点停在正中
        float a = (TRIP_A0 + (TRIP_A1 - TRIP_A0) * (pm >= 0 ? pm : 500) / 1000.0f) * 3.14159265f / 180;
        float rr = TRIP_R - TRIP_W / 2.0f;
        lv_obj_set_pos(s_pos, (int)lroundf(UK_C + rr * cosf(a)) - 7, (int)lroundf(UK_C + rr * sinf(a)) - 7);
    }

    set_lanes(nav ? &s->lanes : &(mn_lanes_t){0});

    int deg = 0;
    uk_arw_t kind = nav ? uk_nav_arrow(s, &deg) : UK_ARW_NONE;
    uk_arrow_set(s_arrow, kind, deg, C_ARROW, C_ARROW);

    char dist[16] = "--";
    if (nav && s->nav_dir != 'A') {
        char num[12];
        const char *unit;
        uk_dist(s->nav_dist_m, num, sizeof num, &unit);
        snprintf(dist, sizeof dist, "%.*s%s", 8, num, unit[0] == 'k' ? "公里" : "米");
    }
    uk_text(s_dist, "%s", dist);

    bool img = uk_timg_update(s_road, s);
    if (img) {
        // 路名和距离左对齐，比手机发来的字大 10%（目标字高 26，手机 26 号字约 24）
        lv_image_set_pivot(s_road, 0, 0);
        lv_image_set_scale(s_road, ROAD_SC);
    }
    // 内容（路名图、距离、箭头）变了才重排：箭头变了先重新量它的墨迹
    if ((int)kind != s_lay_kind || deg != s_lay_deg || s->img_seq[0] != s_lay_seq || img != s_lay_img ||
        strcmp(dist, s_lay_dist)) {
        if ((int)kind != s_lay_kind || deg != s_lay_deg) arrow_ink();
        s_lay_kind = kind;
        s_lay_deg = deg;
        s_lay_seq = s->img_seq[0];
        s_lay_img = img;
        snprintf(s_lay_dist, sizeof s_lay_dist, "%.*s", (int)sizeof s_lay_dist - 1, dist);
        group_layout(img, dist);
    }
}

const dial_t dial_moto_darkmap = {"darkmap", create, update, NULL, NULL, DIAL_MAIN};
