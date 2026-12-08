// 自行车 · 爬坡剖面（OpenRide 白天主题，320×480 竖屏）
// 顶部状态条，标题「爬坡 第几段/共几段」和本段长度、均坡，中间爬坡剖面（按坡度分段上色，竖线 + 蓝三角是当前位置），
// 下面 2×2：剩余距离、剩余爬升、坡度、剩余均坡（坡度两格按坡度区间整格铺色）。
// 数据来自手机（docs/free-climb.md 第 6 节）：#CS 的爬坡读数（两次之间仪表用轮速推进剩余距离，climb_view.c）、
// #CP 的等距剖面（剖面号和 #CS 对上才画）、#CG 的实时坡度。上色照 free-climb.md 4.8：下坡灰、<3 绿、3–6 黄、
// 6–9 红、9–12 洋红、≥12 紫（bike.h bk_grade_rgb）。#CS 5 秒没更新所有爬坡读数变「--」、不画剖面；
// 坡度格只看 #CG（质量 0 或 5 秒没更新是「--」，不铺色）。爬坡一期手机不知道坡长，共几段、剩余三项是「--」，
// 剖面只画已爬的部分，横轴就是已爬的长度。
// 竖屏坐标归一到 466（横向偏移 78）。圆屏适配：状态条收到中间（同 bike_grid），标题往里收，
// 标题下移 6 px 到圆更宽处，剖面下沿和两行数据格整体上移 14 px，第二行数字再上移 4 px、左格往中间收，避免被圆切；
// 剖面横向按圆内宽度放宽到 56..402。
#include "bike.h"
#include "app.h"
#include "sys.h"
#include "climb_view.h"
#include "shift_chip.h"
#include <stdlib.h>
#include <string.h>

#define INK    0x141414
#define LABEL  0x545A62
#define LINE   0xC9C4BB
#define MARK   0x1F6FEB   // 当前位置的蓝三角

#define CH_X0  56      // 剖面左右（竖屏版 86..377）。圆屏适配：剖面最高点往下放 12 px，左右各放宽约 28 px，
#define CH_X1  402     // 走到最右端时蓝三角（y 88）仍在圆里（D41 用户意见：纵轴上限不高，横向多占）
#define CH_Y0  108     // 剖面最高点（竖屏版 96）
#define CH_Y1  259     // 基线（竖屏版 273）
#define ROW1   269     // 剖面下的格线（竖屏版 283）
#define ROW2   357     // 两行格之间（竖屏版 373）
#define COL_X  229     // 竖分隔线
#define GRADE_MAX 40   // |坡度| 超过它显示「--」、不铺色

static lv_obj_t *s_clock, *s_phone, *s_batt, *s_chip;
static lv_obj_t *s_title, *s_len, *s_avg, *s_chart;
static lv_obj_t *s_left, *s_asc, *s_grade, *s_lavg, *s_grade_fill, *s_lavg_fill;
static ride_state_t s_st;   // 剖面重画时用的那一帧

static lv_obj_t *text(lv_obj_t *p, const lv_font_t *f, uint32_t c, lv_align_t a, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, a, x, y);
    lv_label_set_text(l, t);
    return l;
}

// 格名（左对齐，x 是左边）、单位（右对齐，x1 是右边）
static void head(lv_obj_t *p, int x, int x1, int y, const char *name, const char *unit)
{
    text(p, &font_cn_20, LABEL, LV_ALIGN_TOP_LEFT, x, y, name);
    text(p, &font_cn_20, LABEL, LV_ALIGN_TOP_RIGHT, x1 - UK_W, y, unit);
}

// 大数字：中心 cx，y 是行框顶
static lv_obj_t *num(lv_obj_t *p, int cx, int y)
{
    return text(p, &font_rc_40, INK, LV_ALIGN_TOP_MID, cx - UK_C, y, "--");
}

// 剖面横轴：[x0_m, x1_m] 是第一个点到画面右边的坡上距离
static void span(const ride_state_t *s, float *x0_m, float *x1_m)
{
    float end = s->profile_start_m + (float)(s->profile_n - 1) * s->profile_step_m;
    *x0_m = s->profile_start_m;
    *x1_m = s->profile_start_m == 0 && s->climb_len_m > end ? s->climb_len_m : end;
}

// 剖面：每段按坡度上色的面积（下面整块矩形 + 上面斜边一个三角），描黑边；当前位置竖线 + 蓝三角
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
    float bot = CH_Y1 - 14;              // 最低点离基线留一点色块
    float ky = (bot - CH_Y0) / (float)(hi - lo);
#define PX(i) (CH_X0 + (float)(i) * s->profile_step_m * kx)
#define PY(i) (bot - (s->profile_dm[i] - lo) * ky)

    lv_draw_triangle_dsc_t td;
    lv_draw_triangle_dsc_init(&td);
    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    for (int i = 0; i + 1 < n; i++) {
        float g = (s->profile_dm[i + 1] - s->profile_dm[i]) / 10.0f / s->profile_step_m * 100;
        lv_color_t c = lv_color_hex(bk_grade_rgb(g));
        td.color = rd.bg_color = c;
        float xa = PX(i), xb = PX(i + 1), ya = PY(i), yb = PY(i + 1), yl = ya > yb ? ya : yb;
        td.p[0].x = xa; td.p[0].y = ya;
        td.p[1].x = xb; td.p[1].y = yb;
        td.p[2].x = ya < yb ? xa : xb; td.p[2].y = yl + 1;
        lv_draw_triangle(L, &td);
        lv_area_t r = {(int32_t)floorf(xa), (int32_t)floorf(yl) - 1, (int32_t)ceilf(xb), CH_Y1};
        lv_draw_rect(L, &rd, &r);
    }
    lv_draw_line_dsc_t ld;
    lv_draw_line_dsc_init(&ld);
    ld.color = lv_color_hex(INK);
    ld.width = 3;
    ld.round_start = ld.round_end = 1;
    for (int i = 0; i + 1 < n; i++) {
        ld.p1.x = PX(i); ld.p1.y = PY(i);
        ld.p2.x = PX(i + 1); ld.p2.y = PY(i + 1);
        lv_draw_line(L, &ld);
    }
    // 两端竖线收口
    ld.width = 2;
    ld.p1.x = ld.p2.x = PX(0); ld.p1.y = PY(0); ld.p2.y = CH_Y1;
    lv_draw_line(L, &ld);
    ld.p1.x = ld.p2.x = PX(n - 1); ld.p1.y = PY(n - 1);
    lv_draw_line(L, &ld);

    if (s->climb_done_m < 0) return;
    float x = CH_X0 + (s->climb_done_m - x0_m) * kx;
    if (x < CH_X0) x = CH_X0;
    if (x > CH_X1) x = CH_X1;
    ld.color = lv_color_hex(INK);
    ld.width = 2;
    ld.p1.x = ld.p2.x = x; ld.p1.y = CH_Y0 - 6; ld.p2.y = CH_Y1;
    lv_draw_line(L, &ld);
    td.color = lv_color_hex(MARK);
    td.p[0].x = x - 9; td.p[0].y = CH_Y0 - 20;
    td.p[1].x = x + 9; td.p[1].y = CH_Y0 - 20;
    td.p[2].x = x; td.p[2].y = CH_Y0 - 6;
    lv_draw_triangle(L, &td);
#undef PX
#undef PY
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, BK_D_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    // 坡度两格的铺色（在格线、文字下面）
    s_grade_fill = uk_box(p, COL_X, UK_W - ROW2, 0, BK_D_BG, 0, LV_ALIGN_TOP_LEFT, 0, ROW2);
    s_lavg_fill = uk_box(p, UK_W - COL_X, UK_W - ROW2, 0, BK_D_BG, 0, LV_ALIGN_TOP_LEFT, COL_X, ROW2);

    // 状态条：时间 · 手机点 · 电量（同 bike_grid）
    s_clock = uk_label(p, &font_rcb_20, INK, LV_ALIGN_TOP_RIGHT, 205 - UK_W, 13);
    s_phone = uk_dot(p, 5, BK_D_ERR, LV_ALIGN_TOP_LEFT, 219, 17);
    // 电量：公共电池图标（外壳 46×21 + 正极帽），框里写数字
    s_batt = uk_batt(p, UK_BATT_LINE, 50, 21, INK, UK_BATT_NO_DIM);
    lv_obj_align(s_batt, LV_ALIGN_TOP_LEFT, 241, 11);
    uk_batt_num(s_batt, &font_rcb_20);
    uk_box(p, UK_W, 1, 0, LINE, 0, LV_ALIGN_TOP_LEFT, 0, 34);

    // 标题：爬坡 第几段/共几段；本段长度 · 均坡
    s_title = text(p, &font_cn_20, INK, LV_ALIGN_TOP_LEFT, 92, 47, "爬坡 --/--");
    lv_obj_t *r = lv_obj_create(p);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(r, 7, 0);
    lv_obj_align(r, LV_ALIGN_TOP_RIGHT, 374 - UK_W, 47);
    s_len = text(r, &font_cn_20, INK, LV_ALIGN_DEFAULT, 0, 0, "-- km");
    uk_box(r, 4, 4, 2, INK, 0, LV_ALIGN_DEFAULT, 0, 0);
    s_avg = text(r, &font_cn_20, INK, LV_ALIGN_DEFAULT, 0, 0, "均 --%");

    // 剖面基线和剖面
    uk_box(p, CH_X1 - CH_X0, 3, 0, INK, 0, LV_ALIGN_TOP_LEFT, CH_X0, CH_Y1 - 1);
    s_chart = lv_obj_create(p);
    lv_obj_remove_style_all(s_chart);
    lv_obj_remove_flag(s_chart, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_chart, UK_W, UK_W);
    lv_obj_add_event_cb(s_chart, chart_draw, LV_EVENT_DRAW_MAIN, NULL);

    // 格线
    uk_box(p, UK_W, 2, 0, LINE, 0, LV_ALIGN_TOP_LEFT, 0, ROW1);
    uk_box(p, UK_W, 2, 0, LINE, 0, LV_ALIGN_TOP_LEFT, 0, ROW2);
    uk_box(p, 2, UK_W - ROW1 - 2, 0, LINE, 0, LV_ALIGN_TOP_LEFT, COL_X, ROW1 + 2);

    head(p, 84, 219, ROW1 + 10, "剩余距离", "km");
    head(p, 240, 377, ROW1 + 10, "剩余爬升", "m");
    s_left = num(p, 152, ROW1 + 52);
    s_asc = num(p, 308, ROW1 + 52);

    head(p, 84, 219, ROW2 + 10, "坡度", "%");
    head(p, 240, 377, ROW2 + 10, "剩余均坡", "%");
    s_grade = num(p, 165, ROW2 + 46);
    s_lavg = num(p, 302, ROW2 + 46);

    s_chip = shift_chip_create(p, 10);
}

// 坡度 x10 → 一位小数；-1 是「不知道」
static void pct_x10(lv_obj_t *l, bool ok, int v)
{
    if (ok && v != -1) uk_text(l, "%.1f", v / 10.0f);
    else uk_text(l, "--");
}

static void update(const ride_state_t *s)
{
    struct tm now;
    if (sys_clock(&now)) uk_text(s_clock, "%d:%02d", now.tm_hour, now.tm_min);
    else uk_text(s_clock, "--:--");
    uk_bg(s_phone, s->phone_connected ? BK_D_OK : BK_D_ERR);
    uk_batt_set(s_batt, s->sys_batt ? s->sys_batt_pct : -1);

    bool live = climb_view_live(s, uk_now_ms);
    // 过坡顶（#CS 状态 3）标题换成「登顶」（free-climb.md 4.9），10 秒后 app.c 切回原表盘
    const char *head = live && s->climb_state == 3 ? "登顶" : "爬坡";
    if (live && s->climb_idx > 0 && s->climb_cnt > 0) uk_text(s_title, "%s %d/%d", head, s->climb_idx, s->climb_cnt);
    else if (live && s->climb_idx > 0) uk_text(s_title, "%s %d/--", head, s->climb_idx);
    else uk_text(s_title, "%s --/--", head);
    if (live && s->climb_len_m > 0) uk_text(s_len, "%.1f km", s->climb_len_m / 1000.0f);
    else uk_text(s_len, "-- km");
    if (live && s->climb_avg_x10 != -1) uk_text(s_avg, "均 %.1f%%", s->climb_avg_x10 / 10.0f);
    else uk_text(s_avg, "均 --%%");

    if (live && s->climb_left_m >= 0) uk_text(s_left, "%.2f", s->climb_left_m / 1000.0f);
    else uk_text(s_left, "--");
    if (live && s->climb_asc_left_m >= 0) uk_text(s_asc, "%d", (int)s->climb_asc_left_m);
    else uk_text(s_asc, "--");
    // |坡度| 超过 GRADE_MAX 当无效（GPS 粗略坡度会跳出离谱值，真实道路极少超过 30%），同 bike_segment
    bool lavg_ok = live && s->climb_left_avg_x10 != -1 && abs(s->climb_left_avg_x10) <= GRADE_MAX * 10;
    pct_x10(s_lavg, lavg_ok, s->climb_left_avg_x10);
    uk_bg(s_lavg_fill, lavg_ok ? bk_grade_rgb(s->climb_left_avg_x10 / 10.0f) : BK_D_BG);

    // 实时坡度：格子放整数（free-climb.md 4.3）
    float g = climb_view_grade(s, uk_now_ms);
    if (fabsf(g) > GRADE_MAX) g = NAN;
    if (isnan(g)) uk_text(s_grade, "--");
    else uk_text(s_grade, "%d", (int)lroundf(g));
    uk_bg(s_grade_fill, isnan(g) ? BK_D_BG : bk_grade_rgb(g));

    // 剖面：读数或剖面变了才重画
    bool redraw = live != climb_view_live(&s_st, uk_now_ms) || s->profile_id != s_st.profile_id ||
                  s->profile_n != s_st.profile_n || s->climb_pid != s_st.climb_pid ||
                  s->climb_done_m != s_st.climb_done_m || s->climb_len_m != s_st.climb_len_m ||
                  memcmp(s->profile_dm, s_st.profile_dm, sizeof s->profile_dm) != 0;
    s_st = *s;
    if (redraw) lv_obj_invalidate(s_chart);
    shift_chip_update(s_chip, s);
}

const dial_t dial_bike_climb = {"climb", create, update, NULL, NULL, DIAL_MAIN};
