// 自行车 · 赛段：上面地图，中间一条赛段栏（黑底「↔ 剩余距离」、
// 方格旗过渡、橙底时钟和剩余时间），下面海拔剖面，最下两格车速、坡度。
// 按竖长方形码表屏排版，圆屏取下半段：以赛段栏和数据格为主，圆心落在两格分隔线上，
// 顶部状态栏和地图上的按钮在圆外。版面左右延伸到圆边（竖屏宽 382 px，两边由圆自然切掉）。
// 没有赛段数据源，赛段读数换成现有数据（2026-12-08 用户定）：
// - 地图：手机推来的底图和路线（uk_map.c，全彩帧 fmt 2 或四色底图兜底），车头朝上、俯视。配色：地面 #E0EBCF、
//   道路白、水面 #96DCFF、绿地 #C8E3B0（取地面往绿偏）；路线橙 #FFAA00 带近黑描边，车后走过的青色 #40E8E6；
//   车标是蓝底白边白箭头圆点，在 (236, 132)；右下角比例尺「50m」带左端短竖的横线（1.2 m/px → 42 px）。
//   路线上的箭头花纹、赛段起终点图标、地图按钮不画。没有地图时地图区是地面色，车标、比例尺不画。
// - 「↔」后面：导航到终点的剩余距离（#e 剩余米），1 km 以下「850m」，以上两位小数「3.25km」；没导航是「--km」。
// - 橙底时钟后面：预计剩余时间。导航给的到达时刻（#e）减现在的时钟；时钟没对上时按剩余距离 ÷ 当前车速（≥ 3 km/h）算；
//   1 小时以内「12min」，以上「1h05」；都没有是「--」。
// - 剖面：爬坡的 #CP 等距剖面和 #CS 读数（同 bike_climb，climb_view.h），按坡度分段上色（bk_grade_rgb），已骑过的部分灰色，
//   当前位置一根黑竖线；#CS 5 秒没更新或剖面号对不上时只画空白底和基线。
// - 坡度来自手机 #CG（5 秒没更新是「--」）。坡度格底部一块斜顶色块随实时坡度变：
//   顶边是真实斜度，每 100 px 水平升高「坡度」px（格宽 233 px，8.7% 整宽升 20 px），上坡左低右高、下坡左高右低。
//   低端高 36 + 6·|g| px（|g| 封顶 15% 只用于这个高度，斜度不封顶）；高端要是超过格子上沿（y 316），整块往下压，
//   低端跟着降，斜度不变；|g| 超过约 64% 时斜边本身比格子高，超出的部分在格子上沿截平（对象只有格子那么大）。
//   颜色 bk_grade_rgb(g)（同剖面分级色，下坡灰）。#CG 无效、超时或 |g| > 40%（GPS 粗略坡度的跳值）不画、数字「--」。数字黑字压在色块上。车速有数据。
#include "bike.h"
#include "app.h"
#include "climb_view.h"
#include "sys.h"
#include "uk_map.h"
#include <string.h>

#define C_MAP    0xE1E6CA   // 地图地面色
#define C_BLACK  0x020002
#define C_ORANGE 0xFE6203
#define C_WHITE  0xFFFFFF
#define C_INK    0x111111
#define C_SEP    0xE4E4E4   // 两格分隔线
#define C_BASE   0x9E9E9E   // 剖面基线（「已骑过」的灰）
#define SPD_R    207        // 车速数字右沿、单位左沿

enum {
    MAP_B = 159,            // 地图底边 = 赛段栏顶
    BAR_B = 211,            // 赛段栏底 = 剖面顶
    PRO_B = 314,            // 剖面底 = 数据格顶
    EDGE_T = 235, EDGE_B = 225,   // 黑底右边的斜边：顶、底的 x
    FLAG_X1 = 262,          // 方格旗淡出到这里
    SEP_X = 232,
};

// 地图
#define CAR_X 236
#define CAR_Y 132
#define CAR_R 17
#define CAR_FILL 0x107DFF
#define C_SCALE 0x111111
// 地图叠加（G5）：浅底；地图只有顶上一条，限速牌在左上、巡航标签在顶上正中
static const uk_map_ovl_t OVL = {{0xE0B000, 0xD84A10, 0x8E0E16}, {0x2DB84C, 0xF2B90C, 0xE5262A}, 0x9AB0C8, 3, 26, 20, 0x1A1610};
static const uk_map_hud_t HUD = {130, 88, 229, 6, 42, 0xFFFFFF, 0x1A1610, &font_mb_28};
static lv_obj_t *s_hud;
static const uk_map_style_t MAP = {0, 0, UK_W, MAP_B, 0, CAR_X, CAR_Y, 1.2f, {C_MAP, 0xFCFFF6, 0xC8E3B0, 0x96DCFF}, C_MAP,
                                   0xFFAA00, 0x1A1610, 0x40E8E6, 9, 3, true, false, 11, .ovl = &OVL};
#define GRADE_MAX 40        // |坡度| 超过它显示「--」、不画色块：真实道路极少超过 30%
#define SCALE_M  50
#define SCALE_X  335        // 比例尺横线左端
#define SCALE_Y  150        // 横线顶

// 剖面（赛段栏下沿到数据格上沿之间，左右收进圆里）
#define CH_X0 24
#define CH_X1 442
#define CH_Y0 222           // 剖面最高点
#define CH_BOT (PRO_B - 2)  // 基线顶

static lv_obj_t *s_speed, *s_grade, *s_remain, *s_time, *s_map, *s_car, *s_scale, *s_chart;
static lv_obj_t *s_wedge;
static int s_wedge_x10 = INT32_MIN;   // 色块现在画的坡度 ×10，INT32_MIN = 不画

// 坡度格底部的斜顶色块（见文件头）。格子 x SEP_X+1..屏右、y W_TOP..屏底，对象就是格子大小，超出的被裁掉
#define W_TOP (PRO_B + 2)
static void wedge_draw(lv_event_t *e)
{
    if (s_wedge_x10 == INT32_MIN) return;
    float g = s_wedge_x10 / 10.0f, a = fabsf(g);
    float x0 = SEP_X + 1, x1 = UK_W;
    float rise = (x1 - x0) * a / 100;                  // 真实斜度
    float low = 36 + 6 * (a > 15 ? 15 : a);            // 低端高
    if (low + rise > UK_W - W_TOP) low = UK_W - W_TOP - rise;   // 高端顶到格子上沿：整块往下压
    if (low < 0) low = 0;
    float ylow = UK_W - low, yhigh = ylow - rise;
    float yl = g < 0 ? yhigh : ylow, yr = g < 0 ? ylow : yhigh;
    lv_layer_t *L = lv_event_get_layer(e);
    lv_draw_triangle_dsc_t td;
    lv_draw_triangle_dsc_init(&td);
    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    td.color = rd.bg_color = lv_color_hex(bk_grade_rgb(g));
    td.p[0].x = x0; td.p[0].y = yl;
    td.p[1].x = x1; td.p[1].y = yr;
    td.p[2].x = yl < yr ? x0 : x1; td.p[2].y = ylow + 1;
    lv_draw_triangle(L, &td);
    lv_area_t r = {(int32_t)x0, (int32_t)floorf(ylow), UK_W - 1, UK_W - 1};
    lv_draw_rect(L, &rd, &r);
}

static DIAL_BSS ride_state_t s_st;   // 剖面重画时用的那一帧

// 剖面横轴：[x0_m, x1_m] 是第一个点到画面右边的坡上距离（同 bike_climb）
static void span(const ride_state_t *s, float *x0_m, float *x1_m)
{
    float end = s->profile_start_m + (float)(s->profile_n - 1) * s->profile_step_m;
    *x0_m = s->profile_start_m;
    *x1_m = s->profile_start_m == 0 && s->climb_len_m > end ? s->climb_len_m : end;
}

// 一段剖面：(xa, ya)–(xb, yb) 的斜边下面填到基线
static void fill_seg(lv_layer_t *L, float xa, float ya, float xb, float yb, uint32_t c)
{
    if (xb <= xa) return;
    lv_draw_triangle_dsc_t td;
    lv_draw_triangle_dsc_init(&td);
    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    td.color = rd.bg_color = lv_color_hex(c);
    float yl = ya > yb ? ya : yb;
    td.p[0].x = xa; td.p[0].y = ya;
    td.p[1].x = xb; td.p[1].y = yb;
    td.p[2].x = ya < yb ? xa : xb; td.p[2].y = yl + 1;
    lv_draw_triangle(L, &td);
    lv_area_t r = {(int32_t)floorf(xa), (int32_t)floorf(yl) - 1, (int32_t)ceilf(xb) - 1, CH_BOT - 1};
    lv_draw_rect(L, &rd, &r);
}

// 剖面：每段按坡度上色，当前位置左边灰色，当前位置一根黑竖线
static void chart_draw(lv_event_t *e)
{
    const ride_state_t *s = &s_st;
    if (!climb_view_live(s, uk_now_ms) || !climb_view_profile_ok(s)) return;
    lv_layer_t *L = lv_event_get_layer(e);
    int n = s->profile_n;
    int32_t lo = s->profile_dm[0], hi = lo;
    for (int i = 1; i < n; i++) {
        if (s->profile_dm[i] < lo) lo = s->profile_dm[i];
        if (s->profile_dm[i] > hi) hi = s->profile_dm[i];
    }
    if (hi - lo < 200) hi = lo + 200;   // 起伏不到 20 m 时按 20 m 画，平缓的坡不被放大成陡坡
    float x0_m, x1_m;
    span(s, &x0_m, &x1_m);
    float kx = (CH_X1 - CH_X0) / (x1_m - x0_m);
    float bot = CH_BOT - 8;              // 最低点离基线留一点色块
    float ky = (bot - CH_Y0) / (float)(hi - lo);
    float xd = s->climb_done_m >= 0 ? CH_X0 + (s->climb_done_m - x0_m) * kx : CH_X0;
    if (xd < CH_X0) xd = CH_X0;
    if (xd > CH_X1) xd = CH_X1;
    for (int i = 0; i + 1 < n; i++) {
        float xa = CH_X0 + i * s->profile_step_m * kx, xb = CH_X0 + (i + 1) * s->profile_step_m * kx;
        float ya = bot - (s->profile_dm[i] - lo) * ky, yb = bot - (s->profile_dm[i + 1] - lo) * ky;
        float g = (s->profile_dm[i + 1] - s->profile_dm[i]) / 10.0f / s->profile_step_m * 100;
        // 当前位置落在这一段里：在那一点切开，左边灰、右边坡度色
        float xm = xd < xa ? xa : xd > xb ? xb : xd;
        float ym = ya + (yb - ya) * (xm - xa) / (xb - xa);
        fill_seg(L, xa, ya, xm, ym, C_BASE);
        fill_seg(L, xm, ym, xb, yb, bk_grade_rgb(g));
    }
    if (s->climb_done_m < 0) return;
    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    rd.bg_color = lv_color_hex(C_BLACK);
    lv_area_t a = {(int32_t)xd - 1, CH_Y0 - 6, (int32_t)xd, CH_BOT - 1};
    lv_draw_rect(L, &rd, &a);
}

// 比例尺：横线 + 左端短竖
static void scale_draw(lv_event_t *e)
{
    lv_layer_t *L = lv_event_get_layer(e);
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = lv_color_hex(C_SCALE);
    int w = (int)lroundf(SCALE_M / MAP.m_px);
    lv_area_t h = {SCALE_X, SCALE_Y, SCALE_X + w - 1, SCALE_Y + 2};
    lv_draw_rect(L, &r, &h);
    lv_area_t v = {SCALE_X, SCALE_Y - 7, SCALE_X + 2, SCALE_Y + 2};
    lv_draw_rect(L, &r, &v);
}

// 赛段栏：黑底斜切、方格旗过渡、橙底；「↔」图标和秒差前面的时钟图标
static void bar_draw(lv_event_t *e)
{
    lv_layer_t *L = lv_event_get_layer(e);
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);

    // 橙底整条，黑底按斜边逐行盖上
    r.bg_color = lv_color_hex(C_ORANGE);
    lv_area_t a = {0, MAP_B, UK_W - 1, BAR_B - 1};
    lv_draw_rect(L, &r, &a);
    r.bg_color = lv_color_hex(C_BLACK);
    for (int y = MAP_B; y < BAR_B; y++) {
        int x = EDGE_T + (EDGE_B - EDGE_T) * (y - MAP_B) / (BAR_B - MAP_B);
        lv_area_t s = {0, y, x - 1, y};
        lv_draw_rect(L, &r, &s);
    }
    // 方格旗：6 px 白格，斜边右侧开始，往右淡出
    r.bg_color = lv_color_hex(C_WHITE);
    for (int y = MAP_B + 2, j = 0; y + 6 <= BAR_B; y += 6, j++) {
        int edge = EDGE_T + (EDGE_B - EDGE_T) * (y + 3 - MAP_B) / (BAR_B - MAP_B);
        for (int x = edge + ((j & 1) ? 6 : 0); x < FLAG_X1; x += 12) {
            r.bg_opa = (lv_opa_t)(230 * (FLAG_X1 - x) / (FLAG_X1 - EDGE_B));
            lv_area_t s = {x, y, x + 5, y + 5};
            lv_draw_rect(L, &r, &s);
        }
    }
    r.bg_opa = LV_OPA_COVER;

    // ↔：横杆 + 两端实心三角
    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    l.color = lv_color_hex(C_WHITE);
    l.width = 3;
    l.p1.x = 72; l.p1.y = 185;
    l.p2.x = 90; l.p2.y = 185;
    lv_draw_line(L, &l);
    lv_draw_triangle_dsc_t t;
    lv_draw_triangle_dsc_init(&t);
    t.color = lv_color_hex(C_WHITE);
    t.p[0].x = 66; t.p[0].y = 185; t.p[1].x = 74; t.p[1].y = 179; t.p[2].x = 74; t.p[2].y = 191;
    lv_draw_triangle(L, &t);
    t.p[0].x = 96; t.p[0].y = 185; t.p[1].x = 88; t.p[1].y = 179; t.p[2].x = 88; t.p[2].y = 191;
    lv_draw_triangle(L, &t);

    // 时钟：白圆 + 橙色时针分针
    r.bg_color = lv_color_hex(C_WHITE);
    r.radius = LV_RADIUS_CIRCLE;
    lv_area_t c = {263, 172, 289, 198};
    lv_draw_rect(L, &r, &c);
    l.color = lv_color_hex(C_ORANGE);
    l.round_start = l.round_end = 1;
    l.p1.x = 275; l.p1.y = 177; l.p2.x = 275; l.p2.y = 187;
    lv_draw_line(L, &l);
    l.p1.x = 275; l.p1.y = 187; l.p2.x = 282; l.p2.y = 187;
    lv_draw_line(L, &l);
}

static lv_obj_t *text(lv_obj_t *p, const lv_font_t *f, uint32_t c, lv_align_t al, int x, int y, const char *s)
{
    lv_obj_t *o = uk_label(p, f, c, al, x, y);
    lv_label_set_text(o, s);
    return o;
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_WHITE, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    uk_box(p, UK_W, MAP_B, 0, C_MAP, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    s_map = uk_map(p, &MAP);
    s_car = uk_map_car(p, CAR_X, CAR_Y, CAR_R, CAR_FILL);
    s_scale = lv_obj_create(p);
    lv_obj_remove_style_all(s_scale);
    lv_obj_remove_flag(s_scale, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_scale, UK_W, MAP_B);
    lv_obj_add_event_cb(s_scale, scale_draw, LV_EVENT_DRAW_MAIN, NULL);
    char sc[8];
    snprintf(sc, sizeof sc, "%dm", SCALE_M);
    text(s_scale, &font_cn_20, C_SCALE, LV_ALIGN_TOP_RIGHT, SCALE_X + (int)lroundf(SCALE_M / MAP.m_px) - UK_W, SCALE_Y - 27, sc);
    lv_obj_add_flag(s_scale, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t *bar = lv_obj_create(p);
    lv_obj_remove_style_all(bar);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(bar, UK_W, UK_W);
    lv_obj_add_event_cb(bar, bar_draw, LV_EVENT_DRAW_MAIN, NULL);

    // 导航剩余距离、剩余时间
    s_remain = text(p, &font_mb_28, C_WHITE, LV_ALIGN_TOP_LEFT, 100, 169, "--km");
    s_time = text(p, &font_mb_28, C_WHITE, LV_ALIGN_TOP_LEFT, 300, 169, "--");

    // 剖面：空白底 + 基线，爬坡剖面画在上面
    uk_box(p, UK_W, 2, 0, C_BASE, 0, LV_ALIGN_TOP_LEFT, 0, PRO_B - 2);
    s_chart = lv_obj_create(p);
    lv_obj_remove_style_all(s_chart);
    lv_obj_remove_flag(s_chart, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_chart, UK_W, UK_W);
    lv_obj_add_event_cb(s_chart, chart_draw, LV_EVENT_DRAW_MAIN, NULL);
    memset(&s_st, 0, sizeof s_st);

    // 坡度色块（在格线、数字下面）
    s_wedge = lv_obj_create(p);
    lv_obj_remove_style_all(s_wedge);
    lv_obj_remove_flag(s_wedge, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(s_wedge, SEP_X + 1, W_TOP);
    lv_obj_set_size(s_wedge, UK_W - SEP_X - 1, UK_W - W_TOP);
    lv_obj_add_event_cb(s_wedge, wedge_draw, LV_EVENT_DRAW_MAIN, NULL);
    s_wedge_x10 = INT32_MIN;

    // 数据格
    uk_box(p, 2, UK_W - PRO_B - 6, 0, C_SEP, 0, LV_ALIGN_TOP_LEFT, SEP_X - 1, PRO_B + 2);
    text(p, &font_cn_24, C_INK, LV_ALIGN_TOP_MID, 139 - UK_C, 324, "速度");
    text(p, &font_cn_24, C_INK, LV_ALIGN_TOP_MID, 327 - UK_C, 324, "坡度");
    // 数字用 Jost SemiBold。它比原来的字宽，车速连单位右移 16 px，
    // 最宽的「44.4」左下角也留在圆里
    s_speed = uk_label(p, &font_jo6_59, C_INK, LV_ALIGN_TOP_RIGHT, SPD_R - UK_W, 361);
    text(p, &font_cn_14, C_INK, LV_ALIGN_TOP_LEFT, SPD_R, 363, "k");
    text(p, &font_cn_14, C_INK, LV_ALIGN_TOP_LEFT, SPD_R, 377, "m");
    text(p, &font_cn_14, C_INK, LV_ALIGN_TOP_LEFT, SPD_R, 391, "h");
    s_grade = text(p, &font_jo6_59, C_INK, LV_ALIGN_TOP_RIGHT, 357 - UK_W, 362, "--");
    text(p, &font_cn_14, C_INK, LV_ALIGN_TOP_LEFT, 362, 391, "%");
    s_hud = uk_map_hud(p, &HUD);
}

// 预计剩余时间（分钟）：到达时刻减现在；时钟没对上时按剩余距离 ÷ 当前车速。都没有返回 -1
static int remain_min(const ride_state_t *s)
{
    if (!s->nav_active || !s->trip_on || s->trip_remain_m < 0 || s->map_clean) return -1;
    struct tm now;
    if (s->trip_eta >= 0 && sys_clock(&now)) {
        int d = (s->trip_eta / 100 % 24) * 60 + s->trip_eta % 100 - (now.tm_hour * 60 + now.tm_min);
        return d < 0 ? d + 24 * 60 : d;
    }
    if (uk_speed_ok(s) && s->speed_kmh >= 3) return (int)lroundf(s->trip_remain_m / (s->speed_kmh / 3.6f) / 60);
    return -1;
}

static void update(const ride_state_t *s)
{
    uk_show(s_car, uk_map_update(s_map, s) != 0);
    uk_show(s_scale, !lv_obj_has_flag(s_car, LV_OBJ_FLAG_HIDDEN));
    uk_map_hud_set(s_hud, s);

    // 清爽模式（#w）：剩余里程和时间按没有行程显示「--」（这一栏是表盘的骨架，不藏）
    bool trip = s->nav_active && s->trip_on && s->trip_remain_m >= 0 && !s->map_clean;
    int m = s->trip_remain_m;
    if (!trip) uk_text(s_remain, "--km");
    else if (m < 1000) uk_text(s_remain, "%dm", m);
    else if (m < 100000) uk_text(s_remain, "%d.%02dkm", m / 1000, m % 1000 / 10);
    else uk_text(s_remain, "%dkm", m / 1000);
    int t = remain_min(s);
    if (t < 0) uk_text(s_time, "--");
    else if (t < 60) uk_text(s_time, "%dmin", t);
    else uk_text(s_time, "%dh%02d", t / 60, t % 60);

    // 剖面：读数或剖面变了才重画
    bool live = climb_view_live(s, uk_now_ms);
    bool redraw = live != climb_view_live(&s_st, uk_now_ms) || s->profile_id != s_st.profile_id ||
                  s->profile_n != s_st.profile_n || s->climb_pid != s_st.climb_pid ||
                  s->climb_done_m != s_st.climb_done_m || s->climb_len_m != s_st.climb_len_m ||
                  memcmp(s->profile_dm, s_st.profile_dm, sizeof s->profile_dm) != 0;
    s_st = *s;
    if (redraw) lv_obj_invalidate(s_chart);

    bk_kmh(s_speed, uk_speed_ok(s), s->speed_kmh);
    float g = climb_view_grade(s, uk_now_ms);
    if (fabsf(g) > GRADE_MAX) g = NAN;   // 超出常理的坡度（GPS 粗略坡度会跳）当无效
    if (isnan(g)) uk_text(s_grade, "--");
    else uk_text(s_grade, "%d", (int)lroundf(g));
    int gx = isnan(g) ? INT32_MIN : (int)lroundf(g * 10);
    if (gx != s_wedge_x10) {
        s_wedge_x10 = gx;
        lv_obj_invalidate(s_wedge);
    }
}

const dial_t dial_bike_segment = {"segment", create, update, NULL, NULL, DIAL_MAIN};
