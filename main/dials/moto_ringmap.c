// 摩托 · 环圈地图：整屏地图，外圈一道粗环当余光提示（思路学 MotoNav 安卓版息屏路测视频，代码自写）。
// 平时外圈是行程环：没走的绿、走过的灰、白点是现在的位置（uk_trip_ring，#e 剩余里程累出来的进度）。
// 离下一个路口 500 m 内外圈让给转弯倒计时：从 12 点顺时针涨，500 m 时空、到路口时满；
// 500–101 m 黄色 10 px，100 m 内变橙色 14 px，转向箭头和距离也跟着变橙。
// 底部一行小胶囊：剩余里程、到达时刻、剩余红绿灯。
#include <math.h>
#include "uk.h"
#include "uk_map.h"
#include "app.h"

#define C_INK     0x0A0A0A   // 描边
#define C_WHITE_  0xFFFFFF
#define C_NOFIX   0x9A9A9A   // 没有位置时自车标记变灰
#define C_TRACK   0x2B2B2B   // 倒计时环的底槽
#define C_YELLOW  0xFFD21A
#define C_ORANGE  0xFF7A1A
#define C_PILL    0x1E1E22

// 白街区、深灰路、亮绿地、亮蓝水、品红路线（视频里街区发粉是拍摄偏色，实物是白的）
#define C_BLOCK   0xF2F1EF
#define C_ROAD    0x3A3A42
#define C_PARK    0x4CC94A
#define C_WATER   0x4A9BE8
#define C_ROUTE   0xD93AC8

enum {
    RING_R = 226,                 // 外圈中心线半径：最粗 14 px 时外沿 233，贴着屏幕边
    TRIP_W = 8,                   // 行程环宽
    TURN_W = 10, TURN_W_NEAR = 14,
    FAR_M = 500, NEAR_M = 100,
    SPEED_Y = 50,
    MK_X = 233, MK_Y = 251,       // 自车标记框左上角 (MK_X-20, MK_Y)，车在 (233, 275)
    HINT_Y = 362,                 // 转向箭头和距离的竖直中心
    PILL_Y = 418,
};

static lv_obj_t *s_root, *s_map, *s_trip, *s_turn, *s_marker, *s_speed, *s_arrow, *s_dist, *s_unit, *s_pill, *s_pill_t,
    *s_light, *s_light_n, *s_hud;
static bool s_fix;
static float s_shown;             // 倒计时环显示的比例（平滑过）
static int s_turn_pm = -1;        // 画出来的比例 0..1000，-1 = 不画
static bool s_near;
static char s_dir;
static int s_deg;
static uk_map_style_t s_mst;

// ---- 白字四周 8 份黑字垫底当描边 ----
static lv_obj_t *outlined(lv_obj_t *p, const lv_font_t *f, int w, lv_align_t align, int x, int y, int stroke,
                          lv_align_t in)
{
    lv_obj_t *g = lv_obj_create(p);
    lv_obj_remove_style_all(g);
    lv_obj_remove_flag(g, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(g, w, f->line_height + 2 * stroke);
    lv_obj_align(g, align, x, y);
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++)
            if (dx || dy) uk_label(g, f, C_INK, in, dx * stroke + (in == LV_ALIGN_LEFT_MID) * stroke, dy * stroke);
    uk_label(g, f, C_WHITE_, in, (in == LV_ALIGN_LEFT_MID) * stroke, 0);
    return g;
}

static void outlined_set(lv_obj_t *g, const char *t, uint32_t c)
{
    uint32_t n = lv_obj_get_child_count(g);
    for (uint32_t i = 0; i < n; i++) uk_text(lv_obj_get_child(g, i), "%s", t);
    uk_color(lv_obj_get_child(g, n - 1), c);
}

// ---- 转弯倒计时环 ----
static void arc(lv_layer_t *L, float cx, float cy, int r, int w, int a0, int a1, uint32_t c, bool round)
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
    d.rounded = round;
    lv_draw_arc(L, &d);
}

static void turn_draw(lv_event_t *e)
{
    if (s_turn_pm < 0) return;
    lv_layer_t *L = lv_event_get_layer(e);
    float cx = UK_C, cy = UK_C;
    int w = s_near ? TURN_W_NEAR : TURN_W, ro = RING_R + w / 2;
    // 底槽盖住行程环的位置，再画进度（0 在 12 点钟 = LVGL 的 270°，顺时针）
    arc(L, cx, cy, RING_R + TURN_W_NEAR / 2 + 1, TURN_W_NEAR + 2, 0, 360, C_TRACK, false);
    if (s_turn_pm > 2) {
        int a1 = 270 + s_turn_pm * 360 / 1000;
        arc(L, cx, cy, ro, w, 270, a1 >= 630 ? 629 : a1 % 360, s_near ? C_ORANGE : C_YELLOW, true);
    }
}

// ---- 自车标记：白箭头黑描边 ----
static void tri(lv_layer_t *L, lv_draw_triangle_dsc_t *d, float x0, float y0, float x1, float y1, float x2, float y2)
{
    d->p[0].x = x0; d->p[0].y = y0; d->p[1].x = x1; d->p[1].y = y1; d->p[2].x = x2; d->p[2].y = y2;
    lv_draw_triangle(L, d);
}

static void marker_draw(lv_event_t *e)
{
    lv_layer_t *L = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    float x = a.x1, y = a.y1, cx = x + 20;
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color = lv_color_hex(C_INK);
    tri(L, &d, cx, y + 7.5f, cx - 14, y + 42, cx, y + 34);
    tri(L, &d, cx, y + 7.5f, cx, y + 34, cx + 14.5f, y + 42);
    d.color = lv_color_hex(s_fix ? C_WHITE_ : C_NOFIX);
    tri(L, &d, cx, y + 11, cx - 10, y + 36, cx, y + 31);
    tri(L, &d, cx, y + 11, cx, y + 31, cx + 11, y + 36);
}

static lv_obj_t *layer(lv_obj_t *p, int w, int h, lv_event_cb_t cb)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, w, h);
    lv_obj_add_event_cb(o, cb, LV_EVENT_DRAW_MAIN, NULL);
    return o;
}

static const uk_map_hud_t HUD = {330, 100, 229, 6, 318, C_WHITE_, C_PILL, &font_mb_28};

static void create(lv_obj_t *p)
{
    s_fix = false;
    s_shown = 0;
    s_turn_pm = -1;
    s_dir = 0;
    s_root = uk_box(p, UK_W, UK_W, 0, C_BLOCK, 0, LV_ALIGN_CENTER, 0, 0);
    // 视角同 M04/M05：车在 (233, 275)，每像素 0.42 米，全彩帧带立体楼块（楼顶白、背光面浅灰）
    s_mst = (uk_map_style_t){0, 0, UK_W, UK_W, 0, MK_X, 275, 0.42f, {C_BLOCK, C_ROAD, C_PARK, C_WATER}, C_BLOCK,
                             C_ROUTE, C_INK, 0, 9, 2, false, true, .bld_roof = 0xFFFFFF, .bld_side = 0xC4C3C1};
    s_map = uk_map(s_root, &s_mst);

    s_trip = uk_trip_ring(s_root, RING_R, TRIP_W);
    lv_obj_center(s_trip);
    s_turn = layer(s_root, UK_W, UK_W, turn_draw);
    lv_obj_center(s_turn);

    s_marker = layer(s_root, 40, 48, marker_draw);
    lv_obj_set_pos(s_marker, MK_X - 20, MK_Y);

    s_speed = outlined(s_root, &font_mb_44, 140, LV_ALIGN_CENTER, 0, SPEED_Y - UK_C, 3, LV_ALIGN_CENTER);

    // 转向箭头（黑描边）在左，距离在右，整组居中
    s_arrow = uk_arrow(s_root, 64, 64, 1.3f);
    uk_arrow_style_t st = uk_arrow_default_style;
    st.outline = 3;
    st.outline_color = C_INK;
    uk_arrow_set_style(s_arrow, &st);
    // 数字 Montserrat Bold 44（只有数字和 . -），单位 Bold 28；位置在 update 里按数字宽度排
    s_dist = outlined(s_root, &font_mb_44, 150, LV_ALIGN_TOP_LEFT, 0, 0, 3, LV_ALIGN_LEFT_MID);
    s_unit = outlined(s_root, &font_mb_28, 60, LV_ALIGN_TOP_LEFT, 0, 0, 3, LV_ALIGN_LEFT_MID);

    // 行程胶囊：「3.2 km  10:52」+ 红绿灯图标和个数
    // 宽度跟内容走：左右各留 14，文字、灯、个数之间 8 / 4
    s_pill = uk_box(s_root, 100, 30, 15, C_PILL, 0, LV_ALIGN_CENTER, 0, PILL_Y - UK_C);
    lv_obj_set_style_bg_opa(s_pill, LV_OPA_80, 0);
    lv_obj_set_width(s_pill, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(s_pill, 14, 0);
    lv_obj_set_flex_flow(s_pill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_pill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_pill, 6, 0);
    s_pill_t = uk_label(s_pill, &font_mb_20, C_WHITE_, LV_ALIGN_LEFT_MID, 0, 0);
    s_light = uk_light_icon(s_pill, 18, 0, 0);
    lv_obj_set_style_margin_left(s_light, 4, 0);
    s_light_n = uk_label(s_pill, &font_mb_20, C_WHITE_, LV_ALIGN_LEFT_MID, 0, 0);

    s_hud = uk_map_hud(s_root, &HUD);
}

static void update(const ride_state_t *s)
{
    uk_map_update(s_map, s);
    uk_map_hud_set(s_hud, s);

    char buf[12];
    bool ok = uk_speed_ok(s);
    if (ok) snprintf(buf, sizeof buf, "%d", uk_speed(s) % 1000);
    outlined_set(s_speed, ok ? buf : "--", C_WHITE_);

    bool fix = s->pos_ok;
    if (fix != s_fix) {
        s_fix = fix;
        lv_obj_invalidate(s_marker);
    }

    bool nav = s->phone_connected && s->nav_active && !uk_nav_stale(s);
    int deg = 0;
    uk_arw_t kind = nav ? uk_nav_arrow(s, &deg) : UK_ARW_NONE;
    bool straight = kind == UK_ARW_TURN && deg == 0;
    bool countdown = nav && kind != UK_ARW_NONE && kind != UK_ARW_ARRIVE && !straight && s->nav_dist_m >= 0 &&
                     s->nav_dist_m <= FAR_M;
    bool near = countdown && s->nav_dist_m <= NEAR_M;

    // 倒计时环：换路口或刚进 500 m 直接到位，之后每次往目标走 35%
    float target = countdown ? (float)(FAR_M - s->nav_dist_m) / FAR_M : 0;
    if (!countdown || s_turn_pm < 0 || s->nav_dir != s_dir || deg != s_deg) s_shown = target;
    else s_shown += (target - s_shown) * 0.35f;
    if (fabsf(target - s_shown) < 0.002f) s_shown = target;
    else uk_anim_for(300);
    s_dir = s->nav_dir;
    s_deg = deg;
    int pm = countdown ? (int)lroundf(s_shown * 1000) : -1;
    if (pm != s_turn_pm || near != s_near) {
        s_turn_pm = pm;
        s_near = near;
        lv_obj_invalidate(s_turn);
    }

    // 行程环：倒计时时让位；清爽模式（#w）不显示
    uk_show(s_trip, !countdown && !s->map_clean);
    if (!countdown && !s->map_clean) uk_trip_ring_set(s_trip, s);

    uk_show(s_arrow, nav);
    uk_show(s_dist, nav);
    uk_show(s_unit, nav);
    if (nav) {
        uint32_t c = near ? C_ORANGE : C_WHITE_;
        uk_arrow_set(s_arrow, kind, deg, c, c);
        char num[12];
        const char *unit;
        uk_dist(s->nav_dist_m, num, sizeof num, &unit);
        outlined_set(s_dist, num, c);
        outlined_set(s_unit, unit, c);
        // 箭头 64 + 间隔 10 + 数字 + 间隔 3 + 单位，整组水平居中；单位和数字底边对齐
        lv_obj_t *nl = lv_obj_get_child(s_dist, -1), *ul = lv_obj_get_child(s_unit, -1);
        lv_obj_update_layout(nl);
        lv_obj_update_layout(ul);
        int nw = lv_obj_get_width(nl), uw = lv_obj_get_width(ul), x0 = UK_C - (64 + 10 + nw + 3 + uw) / 2;
        lv_obj_align(s_arrow, LV_ALIGN_TOP_LEFT, x0, HINT_Y - 32);
        lv_obj_set_pos(s_dist, x0 + 74 - 3, HINT_Y - lv_obj_get_height(s_dist) / 2);
        lv_obj_set_pos(s_unit, x0 + 74 + nw + 3 - 3, HINT_Y + 15 - lv_obj_get_height(s_unit) / 2 - 2);
    }

    bool pill = nav && s->trip_on && !s->map_clean;
    uk_show(s_pill, pill);
    if (pill) {
        char num[12];
        const char *unit;
        uk_dist(s->trip_remain_m, num, sizeof num, &unit);
        uk_text(s_pill_t, "%.6s%s  %02d:%02d", num, unit, (s->trip_eta / 100) % 100, s->trip_eta % 100);
        uk_show(s_light, s->trip_lights > 0);
        uk_show(s_light_n, s->trip_lights > 0);
        uk_text(s_light_n, "%d", s->trip_lights % 100);
    }
}

const dial_t dial_moto_ringmap = {"ringmap", create, update, NULL, NULL, DIAL_MAIN, NULL, 0};
