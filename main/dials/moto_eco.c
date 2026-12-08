// 三段弧的含义和 M04、M05、M06 统一（用户定，2026-12-07）：左弧全程进度、顶弧倾角（has_lean）、右弧离下个路口的进度（junc.h）。
// 三段都是「条 点 条」，圆点在弧上走、两侧弧段跟着断开（空档：顶弧、右弧各 5°，左弧各 6°）。
// 左弧：圆点下方走过的灰、上方没走的薄荷（蓝边）；右弧：换到新路口时圆点在下端，走到路口时到上端。
// 没有数据（没倾角、没行程、不在导航）时圆点停在默认位置（顶 270°、左 180°、右 0°）、40% 透明，弧段都是灰。
// 原来左弧是「转向前 1000 m 起点亮、500 m 内满格」，路口远近现在看右弧。
#include <math.h>
#include "uk.h"
#include "app.h"
#include "junc.h"

#define MINT 0x5ADCB0
#define TRACK 0x6C757D
#define DOT 0x495860
#define EDGE 0x4A66D2   // 左弧亮起部分的蓝色外沿（比 #5E75C7 更饱和一点）
#define LEFT_DOT 0xADB6BC
#define WHITE 0xE8E8E8
#define ACTION_Y 332
#define TEXT_X 233
#define DIST_Y 271
#define UNIT_Y 283
#define DIST_WIDTH 280
#define DIST_SCALE 269   // 105% 等比，Lato 60 数字墨高 43 -> 45
#define ACTION_SCALE 236 // 92% 等比，粗体动作字高 30 -> 28

static lv_obj_t *s_arrow, *s_dist, *s_unit, *s_action, *s_road, *s_road_empty, *s_trip, *s_left, *s_left_e, *s_left_dot;
static lv_obj_t *s_left_lo, *s_top[2], *s_top_dot, *s_right[2], *s_right_dot;
static junc_t s_junc;
enum { ARC_R = 202 };

// 弧段画在 d0..d1 度（可跨 0°），太短就藏起来（同 moto_lightmap）
static void seg(lv_obj_t *a, float d0, float d1)
{
    int s0 = (int)lroundf(d0), len = (int)lroundf(d1) - s0;
    uk_show(a, len >= 1);
    if (len < 1) return;
    lv_arc_set_rotation(a, (s0 % 360 + 360) % 360);
    lv_arc_set_bg_angles(a, 0, len);
}

// 圆点放在半径 r、角度 deg（0° 是 3 点钟，顺时针）
static void dot_at(lv_obj_t *d, int r, float deg)
{
    float a = deg * 3.14159265f / 180;
    lv_obj_align(d, LV_ALIGN_CENTER, (int)lroundf(r * cosf(a)), (int)lroundf(r * sinf(a)));
}

static lv_obj_t *segment(lv_obj_t *p, int x, int y, int r, int width,
                         int start, int sweep, uint32_t color)
{
    lv_obj_t *a = uk_arc(p, r, width, start, sweep, TRACK, color);
    lv_obj_align(a, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_INDICATOR);
    return a;
}

static void create(lv_obj_t *p)
{
    s_junc = (junc_t){0};   // 进表盘时从当前距离起算这一段
    uk_bg(p, 0x0D1111);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    // 三段弧都以屏心为圆心、外沿半径 ARC_R，圆点压在弧的中线上，
    // 和 lightmap 等表盘一样同心排列：顶弧圆点在 270°、左弧圆点在 180°、右弧圆点在 0°。
    s_top[0] = segment(p, UK_C, UK_C, ARC_R, 6, 250, 15, TRACK);
    s_top[1] = segment(p, UK_C, UK_C, ARC_R, 6, 275, 15, TRACK);
    s_top_dot = uk_dot(p, 5, DOT, LV_ALIGN_CENTER, 0, -(ARC_R - 3));

    s_left_lo = segment(p, UK_C, UK_C, ARC_R, 10, 158, 16, TRACK);
    // 亮起的薄荷段外面包一圈 2 px 蓝边：底下垫一条外沿半径 +2、宽 +4 的蓝弧，只画亮起部分
    s_left_e = uk_arc(p, ARC_R + 2, 14, 186, 25, 0, EDGE);
    lv_obj_set_style_arc_rounded(s_left_e, true, LV_PART_INDICATOR);
    s_left = segment(p, UK_C, UK_C, ARC_R, 10, 186, 25, MINT);
    s_left_dot = uk_dot(p, 6, DOT, LV_ALIGN_CENTER, -(ARC_R - 5), 0);

    s_right[0] = segment(p, UK_C, UK_C, ARC_R, 5, 340, 15, TRACK);
    s_right[1] = segment(p, UK_C, UK_C, ARC_R, 5, 5, 15, TRACK);
    s_right_dot = uk_dot(p, 5, DOT, LV_ALIGN_CENTER, ARC_R - 3, 0);

    s_arrow = uk_arrow(p, 200, 128, 1);
    lv_obj_align(s_arrow, LV_ALIGN_CENTER, 222 - UK_C, 165 - UK_C);
    uk_arrow_style_t arrow = uk_arrow_default_style;
    arrow.round_cap = true;
    arrow.head = UK_ARROW_OPEN_V;
    arrow.head_width = 2.9f;
    arrow.head_length = 1.6f;
    arrow.head_pen = 1.1f;
    arrow.head_round = true;
    uk_arrow_set_style(s_arrow, &arrow);

    s_dist = uk_label(p, &font_lato_60, WHITE, LV_ALIGN_CENTER, 0, DIST_Y - UK_C);
    s_unit = uk_label(p, &font_lato_60, WHITE, LV_ALIGN_CENTER, 0, UNIT_Y - UK_C);
    s_action = uk_label(p, &font_cnb_32, MINT, LV_ALIGN_CENTER, TEXT_X - UK_C, ACTION_Y - UK_C);
    lv_obj_set_style_transform_pivot_x(s_action, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(s_action, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(s_action, ACTION_SCALE, 0);
    lv_obj_set_style_transform_pivot_x(s_dist, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(s_dist, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_x(s_unit, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(s_unit, lv_pct(50), 0);
    s_road = uk_timg(p, 0, 349, 0xFF);
    s_road_empty = uk_label(p, &font_cn_24, WHITE, LV_ALIGN_CENTER, TEXT_X - UK_C, 364 - UK_C);
    uk_text(s_road_empty, "--");
    s_trip = uk_label(p, &font_cn_24, 0x929CA2, LV_ALIGN_CENTER, TEXT_X - UK_C, 401 - UK_C);
}

static void update_distance(int metres)
{
    if (metres < 0) {
        lv_obj_set_style_text_font(s_dist, &font_cn_32, 0);
        lv_obj_set_style_transform_scale(s_dist, 256, 0);
        lv_obj_set_pos(s_dist, TEXT_X - UK_C, DIST_Y - UK_C);
        uk_text(s_dist, "--");
        uk_show(s_unit, false);
        return;
    }

    char num[12];
    const char *unit = "m";
    uk_dist(metres, num, sizeof num, &unit);
    const int gap = 14;
    const lv_font_t *font = &font_lato_60;
    lv_point_t digits, suffix;
    lv_text_get_size(&digits, num, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_text_get_size(&suffix, unit, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int scale = DIST_SCALE;
    if ((digits.x + suffix.x) * scale / 256 + gap > DIST_WIDTH) {
        // 超宽时数字和单位一起退到 32 号，不压字。
        font = &font_cn_32;
        scale = 256;
        lv_text_get_size(&digits, num, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        lv_text_get_size(&suffix, unit, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    }
    int shown = digits.x * scale / 256;
    int unit_w = suffix.x * scale / 256;
    int left = TEXT_X - (shown + gap + unit_w) / 2;
    int y = font == &font_lato_60 ? DIST_Y : UNIT_Y;

    lv_obj_set_style_text_font(s_dist, font, 0);
    lv_obj_set_style_text_font(s_unit, font, 0);
    lv_obj_set_style_transform_scale(s_dist, scale, 0);
    lv_obj_set_style_transform_scale(s_unit, scale, 0);
    lv_obj_set_pos(s_dist, left - UK_C + shown / 2, y - UK_C);
    lv_obj_set_pos(s_unit, left + shown + gap - UK_C + unit_w / 2, y - UK_C);
    uk_text(s_dist, "%s", num);
    uk_text(s_unit, "%s", unit);
    uk_show(s_unit, true);
}

static void update_road(const ride_state_t *s, bool nav)
{
    bool present = nav && uk_timg_update(s_road, s);
    if (present) {
        int width = lv_image_get_src_width(s_road);
        int height = lv_image_get_src_height(s_road);
        present = width > 0 && height > 0;
        if (present) {
            const int scale = LV_MIN(256, LV_MIN(310 * 256 / width, 34 * 256 / height));
            // 位图超过独立行的容量时显示占位，避免压字或截断路名。
            present = scale >= 231;
            if (present) {
                lv_image_set_scale(s_road, scale);
                lv_obj_set_pos(s_road, TEXT_X - width / 2, 364 - height * scale / 512);
            }
        }
    }
    uk_show(s_road, present);
    uk_show(s_road_empty, nav && !present);
}

static void update(const ride_state_t *s)
{
    bool nav = s->phone_connected && s->nav_active;
    uk_show(s_arrow, nav);
    uk_show(s_dist, nav);
    if (nav) {
        int deg;
        uk_arw_t kind = uk_nav_arrow(s, &deg);
        uk_arrow_set(s_arrow, kind, deg, MINT, MINT);
        update_distance(s->nav_dist_m);
        uk_text(s_action, "%s", uk_nav_action(s));
    } else {
        uk_show(s_unit, false);
        uk_text(s_action, "%s", s->phone_connected ? "等待导航" : "等待手机连接");
    }
    lv_obj_align(s_action, LV_ALIGN_CENTER, nav ? TEXT_X - UK_C : 0, nav ? ACTION_Y - UK_C : 0);
    update_road(s, nav);

    // 顶弧：倾角 ±60° 到两端（270° ± 20°），右倾往右
    float lean = s->has_lean ? 270 + LV_CLAMP(-60.0f, s->lean_deg, 60.0f) * 20 / 60 : 270;
    seg(s_top[0], 250, lean - 5);
    seg(s_top[1], lean + 5, 290);
    dot_at(s_top_dot, ARC_R - 3, lean);
    lv_obj_set_style_bg_opa(s_top_dot, s->has_lean ? LV_OPA_COVER : LV_OPA_40, 0);

    // 左弧：全程进度，158°（下端，起点）到 211°（上端，终点）
    int trip = nav ? uk_trip_permille(s) : -1;
    float ld = trip >= 0 ? 158 + 53 * trip / 1000.0f : 180;
    seg(s_left_lo, 158, ld - 6);
    seg(s_left, ld + 6, 211);
    seg(s_left_e, ld + 6, 211);
    uk_arc_set(s_left, trip >= 0 ? 1000 : 0);
    uk_arc_set(s_left_e, trip >= 0 ? 1000 : 0);
    dot_at(s_left_dot, ARC_R - 5, ld);
    uk_bg(s_left_dot, trip >= 0 ? LEFT_DOT : DOT);
    lv_obj_set_style_bg_opa(s_left_dot, trip >= 0 ? LV_OPA_COVER : LV_OPA_40, 0);

    // 右弧：离下个路口，20°（下端，刚换到这个路口）到 340°（上端，到路口）
    int jp = junc_permille(&s_junc, nav, s->nav_dir, s->nav_dist_m);
    float rd = jp >= 0 ? 20 - 40 * jp / 1000.0f : 0;
    seg(s_right[0], -20, rd - 5);
    seg(s_right[1], rd + 5, 20);
    dot_at(s_right_dot, ARC_R - 3, rd);
    lv_obj_set_style_bg_opa(s_right_dot, jp >= 0 ? LV_OPA_COVER : LV_OPA_40, 0);
    uk_show(s_trip, nav);
    if (nav) {
        char remain[20], eta[12];
        if (s->trip_on && s->trip_remain_m >= 0)
            snprintf(remain, sizeof remain, "%.1f km", s->trip_remain_m / 1000.0);
        else
            snprintf(remain, sizeof remain, "-- km");
        if (s->trip_on && s->trip_eta >= 0 && s->trip_eta / 100 < 24 && s->trip_eta % 100 < 60)
            snprintf(eta, sizeof eta, "%02d:%02d", s->trip_eta / 100, s->trip_eta % 100);
        else
            snprintf(eta, sizeof eta, "--");
        uk_text(s_trip, "%s / %s", remain, eta);
    }
}

const dial_t dial_moto_eco = {"eco", create, update, NULL, NULL, DIAL_MAIN};
