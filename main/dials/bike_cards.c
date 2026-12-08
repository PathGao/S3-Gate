// 自行车 · 夜间数据格（白天 bike_grid 的夜间版）
// 照 OpenRide 码表固件（GitHub PathGao/openride）夜间主题（方向 B）：八格数据页和「转向横幅 + 四格」页，
// 导航时自动换成横幅加四格。配色照 theme_night：深石板底、圆角深块、格名浅灰左上、单位右上、读数橙色。
// 版式和白天 bike_grid 统一（D7 用户意见）：状态条、行线位置、格名和数字的位置、区间环都和白天一样，
// 白天的格线在这里是块之间的缝。变色格（3 秒功率、心率、坡度）：块底一道色条，数字也换成同一个颜色；
// 心率、功率格名旁区间色小标签（黑字）。绕表盘外沿一圈画区间环（bk_ring）。
// 坡度（#CG）：粗略值灰字、底线中性灰（D8 O1 保留灰线）；累计爬升（#SG）；功率平衡（功率计）写「左/右」，
// 功率计连着却没有平衡数据时格名标黄（D9 O1，OpenRide「源在但没数据」）。左下是本次骑行距离（trip_km，同 bike_trip：有过车速就显示，用户定 2026-12-08）。
// 路名：手机发来的文字图（第 0 栏）原样 1:1 画，按基线对齐、超宽末尾盖「...」；手机 App 改发 20 px 字后（D7 O3）
// 字高就和动作字一样，这里不用改。
#include "bike.h"
#include "app.h"
#include "climb_view.h"
#include "shift_chip.h"
#include "sys.h"
#include <string.h>

// OpenRide theme_night 里 bike.h 没有的几个颜色
#define C_LINE     0x2A323A

// 几何和白天 bike_grid 一样（画布 px）
#define ST_Y    27           // 状态条顶
#define COL_X   231          // 白天的列线：左列块右边到这里，右列块从 COL_X + 2 起
#define ROW0    52           // 状态条下
#define ROW1    146
#define ROW2    240
#define ROW3    334
#define NAME_DY 7            // 格名字顶离格上沿
#define NUM_DY  34           // 数字标签顶离格上沿
#define NUM_SCALE 235        // font_rc_56 等比 92%（同白天）
#define CARD_R  8            // 块的圆角

#define B_TOP    ROW0        // 横幅
#define B_END    (B_TOP + 65)
#define C4_P     83          // 四格行距
#define C4_SCALE 239         // font_rc_72 等比 93%
#define DIST_SCALE 280       // font_rc_40 等比 109%

typedef struct {
    lv_obj_t *card, *name, *unit, *chip, *chip_t, *num;
} cell_t;

static lv_obj_t *s_ride, *s_nav;       // 两个版面
static cell_t s_c8[8], s_c4[4];
static bk_ring_t s_ring;
static lv_obj_t *s_clock, *s_phone, *s_heart, *s_watt, *s_batt;
static lv_obj_t *s_arrow, *s_dist, *s_unit, *s_action, *s_road_box, *s_road, *s_road_none, *s_road_more, *s_alert;

// 第 y0..y1 行在环内能用的左右边（留 m）
static int in_l(int y0, int y1, int m) { return UK_C - LV_MIN(bk_in_half(y0), bk_in_half(y1)) + m; }
static int in_r(int y0, int y1, int m) { return UK_C + LV_MIN(bk_in_half(y0), bk_in_half(y1)) - m; }

static int text_w(const lv_font_t *f, const char *t)
{
    lv_point_t sz;
    lv_text_get_size(&sz, t, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return sz.x;
}

static lv_obj_t *text(lv_obj_t *p, const lv_font_t *f, uint32_t c, lv_align_t a, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, a, x, y);
    lv_label_set_text(l, t);
    return l;
}

// 大数字：中心 cx，y 是标签顶（字顶约再往下 8 px），等比缩放，轴心在上沿中点（同白天）
static lv_obj_t *num_at(lv_obj_t *p, const lv_font_t *f, int scale, int cx, int y)
{
    lv_obj_t *l = uk_label(p, f, BK_N_NUM, LV_ALIGN_TOP_MID, cx - UK_C, y);
    lv_obj_set_style_transform_pivot_x(l, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(l, 0, 0);
    lv_obj_set_style_transform_scale(l, scale, 0);
    lv_label_set_text(l, "--");
    return l;
}

// 一块：左右 x0..x1、上下 y0..y1 的圆角深块，底边留给色条（border bottom，默认 0 宽）
static lv_obj_t *card(lv_obj_t *p, int x0, int y0, int x1, int y1)
{
    lv_obj_t *c = uk_box(p, x1 - x0, y1 - y0, CARD_R, BK_N_CARD, 0, LV_ALIGN_TOP_LEFT, x0, y0);
    lv_obj_set_style_border_side(c, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(c, 0, 0);
    return c;
}

// 格名、单位：字顶 ty，左右边 x0..x1，按这一行在环内的宽度往里收；chip 是格名旁的区间号
static void head(cell_t *c, lv_obj_t *p, int x0, int x1, int ty, const char *name, const char *unit, bool chip)
{
    int nx = LV_MAX(x0, in_l(ty, ty + 20, 6));
    c->name = text(p, &font_cn_20, BK_N_FG2, LV_ALIGN_TOP_LEFT, nx, ty, name);
    c->unit = unit[0] ? text(p, &font_cn_20, BK_N_FG2, LV_ALIGN_TOP_RIGHT, LV_MIN(x1, in_r(ty, ty + 20, 6)) - UK_W, ty, unit) : NULL;
    c->chip = NULL;
    if (chip) {   // 区间号：格名右边 7 px，27×20，区间色底、黑字
        c->chip = uk_box(p, 27, 20, 4, 0xFFFFFF, 0, LV_ALIGN_TOP_LEFT, nx + text_w(&font_cn_20, name) + 7, ty + 3);
        c->chip_t = uk_label(c->chip, &font_cnb_16, 0x000000, LV_ALIGN_CENTER, 0, 0);
        uk_show(c->chip, false);
    }
}

// 变色格：块底色条 bar px、数字换成同色；c = 0 是没有（色条不画、数字橙色）
static void cell_tint(cell_t *c, uint32_t rgb, int bar)
{
    lv_obj_set_style_border_width(c->card, rgb ? bar : 0, 0);
    if (rgb) lv_obj_set_style_border_color(c->card, lv_color_hex(rgb), 0);
    uk_color(c->num, rgb ? rgb : BK_N_NUM);
}

// 区间格：色条 + 数字色 + 区间号；z = 0 都不画
static void cell_zone(cell_t *c, int z, int bar)
{
    cell_tint(c, z ? bk_zone_rgb[z] : 0, bar);
    if (!c->chip) return;
    uk_show(c->chip, z);
    if (z) {
        uk_bg(c->chip, bk_zone_rgb[z]);
        uk_text(c->chip_t, "Z%d", z);
    }
}

// 顶部状态：时间 · 手机点 · 心形（心率带连着）· W（功率计连着）· 电量，居中一簇（同白天）
static void status(lv_obj_t *p)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, LV_SIZE_CONTENT, 22);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(o, 7, 0);
    lv_obj_align(o, LV_ALIGN_TOP_MID, 0, ST_Y);

    s_clock = uk_label(o, &font_rcb_20, BK_N_FG, LV_ALIGN_DEFAULT, 0, 0);
    s_phone = uk_dot(o, 5, BK_N_ERR, LV_ALIGN_DEFAULT, 0, 0);
    // 心率带：红心（公共 uk_heart）
    s_heart = uk_heart(o, BK_N_ERR);
    s_watt = uk_label(o, &font_cnb_20, BK_N_FG, LV_ALIGN_DEFAULT, 0, 0);
    lv_label_set_text(s_watt, "W");
    // 电量：公共电池图标（uk_batt），数字在框里
    s_batt = uk_batt(o, UK_BATT_LINE, 50, 21, BK_N_FG, UK_BATT_NO_DIM);
    uk_batt_num(s_batt, &font_rcb_20);
}

static void status_set(const ride_state_t *s)
{
    struct tm now;
    if (sys_clock(&now)) uk_text(s_clock, "%d:%02d", now.tm_hour, now.tm_min);
    else uk_text(s_clock, "--:--");
    uk_bg(s_phone, s->phone_connected ? BK_N_OK : BK_N_ERR);
    uk_show(s_heart, s->has_hr);
    uk_show(s_watt, s->has_power);
    bool low = s->sys_batt && !s->sys_usb && s->sys_batt_pct <= 20;   // ≤ 20% 没在充电：变红
    uk_batt_color(s_batt, low ? BK_N_ERR : BK_N_FG, UK_BATT_NO_DIM);
    uk_batt_set(s_batt, s->sys_batt ? s->sys_batt_pct : -1);
}

// 一个整屏透明版面
static lv_obj_t *page(lv_obj_t *p)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, UK_W, UK_W);
    lv_obj_set_pos(o, 0, 0);
    return o;
}

// 八格页：四行两列，位置同白天 bike_grid
static const char *const k8_name[8] = {"速度", "踏频", "3秒功率", "心率", "坡度", "累计爬升", "距离", "功率平衡"};
static const char *const k8_unit[8] = {"km/h", "rpm", "W", "bpm", "%", "m", "km", "%"};

static void ride_page(lv_obj_t *p)
{
    s_ride = page(p);
    static const int top[4] = {ROW0 + 1, ROW1 + 2, ROW2 + 2, ROW3 + 2};
    static const int bot[4] = {ROW1, ROW2, ROW3, UK_W};
    for (int i = 0; i < 8; i++) {
        int r = i / 2, col = i % 2, t = top[r];
        cell_t *c = &s_c8[i];
        // 块：左列到 COL_X - 1，右列从 COL_X + 3 起，上下各留 1–2 px 缝；外侧伸出屏外，圆边由区间环盖住
        c->card = col ? card(s_ride, COL_X + 3, t + 1, UK_W + CARD_R, bot[r] - 1)
                      : card(s_ride, -CARD_R, t + 1, COL_X - 1, bot[r] - 1);
        head(c, s_ride, col ? 243 : 86, col ? 378 : 222, t + NAME_DY, k8_name[i], k8_unit[i], i == 2 || i == 3);
        int ybot = t + NUM_DY + 8 + 37;   // 数字字底：在这一行环内的可用宽度里居中
        int cx = col ? (COL_X + 2 + LV_MIN(388, in_r(ybot, ybot, 4))) / 2 : (LV_MAX(78, in_l(ybot, ybot, 4)) + COL_X) / 2;
        c->num = num_at(s_ride, &font_rc_56, NUM_SCALE, cx, t + NUM_DY);
    }
    // 坡度底线 4 px：坡度好（grade_q ≥ 2）时是坡度分级色，粗略或没有时中性灰（D8 O1）
    lv_obj_set_style_border_width(s_c8[4].card, 4, 0);
    lv_obj_set_style_border_color(s_c8[4].card, lv_color_hex(C_LINE), 0);
}

// 四格页：横幅下面 速度 / 距离 / 骑行时间 / 心率，位置同白天 bike_grid 配色 1
static const char *const k4_name[4] = {"速度", "距离", "骑行时间", "心率"};
static const char *const k4_unit[4] = {"km/h", "km", "", "bpm"};

static void nav_page(lv_obj_t *p)
{
    s_nav = page(p);
    for (int i = 0; i < 4; i++) {
        int line = B_END + C4_P * i, ty = line + 6;
        cell_t *c = &s_c4[i];
        c->card = card(s_nav, -CARD_R, line + 2, UK_W + CARD_R, i == 3 ? UK_W : line + C4_P - 1);
        head(c, s_nav, 87, 380, ty, k4_name[i], k4_unit[i], i == 3);
        c->num = num_at(s_nav, &font_rc_72, C4_SCALE, 233, ty + 28);
    }

    // 横幅：圆角深块，橙箭头、白距离和单位，右边「动作 路名」右对齐到 x=378
    card(s_nav, -CARD_R, B_TOP + 1, UK_W + CARD_R, B_END - 1);
    s_arrow = uk_arrow(s_nav, 39, 44, 1);
    uk_arrow_style_t st = uk_arrow_default_style;
    // OpenRide 的大三角头（宽 32、长 14、杆 6 px）。拐法用共用默认：头宽时共用画法自动放大圆弧半径，掉头放得下头
    st.head_width = 32.0f / 6;
    st.head_length = 14.0f / 6;
    uk_arrow_set_style(s_arrow, &st);
    lv_obj_align(s_arrow, LV_ALIGN_TOP_LEFT, 106, B_TOP + 14);
    s_dist = uk_label(s_nav, &font_rc_40, BK_N_FG, LV_ALIGN_TOP_LEFT, 161, B_TOP + 9);
    lv_obj_set_style_transform_pivot_x(s_dist, 0, 0);
    lv_obj_set_style_transform_pivot_y(s_dist, 0, 0);
    lv_obj_set_style_transform_scale(s_dist, DIST_SCALE, 0);
    s_unit = uk_label(s_nav, &font_cn_20, BK_N_FG, LV_ALIGN_TOP_LEFT, 0, 0);
    s_action = uk_label(s_nav, &font_cnb_20, BK_N_FG, LV_ALIGN_TOP_LEFT, 0, 0);
    // 路名：手机发来的文字图（第 0 栏）。放进一个限宽的框里，太长时末尾盖「...」（同 LONG_MODE_DOTS）
    s_road_box = lv_obj_create(s_nav);
    lv_obj_remove_style_all(s_road_box);
    lv_obj_remove_flag(s_road_box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    s_road = uk_timg(s_road_box, 0, 0, LV_OPA_COVER);
    s_road_more = uk_box(s_road_box, 24, 30, 0, BK_N_CARD, 0, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_label_set_text(uk_label(s_road_more, &font_cnb_20, BK_N_FG, LV_ALIGN_RIGHT_MID, 0, 0), "...");
    s_road_none = uk_label(s_nav, &font_cnb_20, BK_N_FG, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_label_set_text(s_road_none, "--");
}

static lv_obj_t *s_chip;   // 换挡提示条（shift_chip.c）

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, BK_N_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    ride_page(p);
    nav_page(p);
    status(p);
    bk_ring_create(&s_ring, p, C_LINE);
    s_alert = uk_alert(p, &font_cn_24, 235);
    s_chip = shift_chip_create(p, 10);
}

// 横幅一行：箭头、距离、单位，右边「动作 路名」右对齐，左边不越过单位（同白天 bike_grid 配色 1）
static void banner_set(const ride_state_t *s)
{
    int deg;
    uk_arw_t kind = uk_nav_arrow(s, &deg);
    uk_arrow_set(s_arrow, kind, deg, BK_N_NUM, BK_N_NUM);
    char num[12];
    const char *unit = "";
    if (s->nav_dist_m >= 0) uk_dist(s->nav_dist_m, num, sizeof num, &unit);
    else strcpy(num, "--");
    uk_text(s_dist, "%s", num);
    int dw = text_w(&font_rc_40, num) * DIST_SCALE / 256;
    uk_text(s_unit, "%s", unit);
    int unit_x = 161 + dw + 4;
    int base = B_TOP + 40;   // 横幅一行的基线
    lv_obj_set_pos(s_unit, unit_x, base - (font_cn_20.line_height - font_cn_20.base_line));
    int left = unit_x + text_w(&font_cn_20, unit) + 6, right = 378;
    int cn_top = base - (font_cnb_20.line_height - font_cnb_20.base_line);

    const char *act = uk_nav_action(s);
    uk_text(s_action, "%s", act);
    int aw = text_w(&font_cnb_20, act), gap = text_w(&font_cnb_20, " ");
    bool road = uk_timg_update(s_road, s);
    uk_show(s_road_box, road);
    uk_show(s_road_none, !road);
    // 文字图左右各带 2 px 透明边，排版按字本身的宽
    int rw = road ? (lv_obj_get_style_width(s_road, 0) - 4) * BK_ROAD_SCALE / 256 : text_w(&font_cnb_20, "--");
    int room = right - left - aw - gap;   // 路名能用的宽
    int show = LV_MIN(rw, LV_MAX(room, 0));
    lv_obj_set_pos(s_action, right - show - gap - aw, cn_top);
    if (road) {
        int rh = lv_obj_get_style_height(s_road, 0) * BK_ROAD_SCALE / 256;
        // uk_timg 按 y=0（屏顶）缩过，这里摆进横幅：以左上角为轴缩到和动作字一样高
        lv_image_set_pivot(s_road, 0, 0);
        lv_image_set_scale(s_road, BK_ROAD_SCALE);
        lv_obj_set_pos(s_road, -2, 0);
        lv_obj_set_size(s_road_box, show, rh);
        // 手机文字图的基线约在图高的 78% 处（Android 字体 ascent ≈ 0.93 字号、图高 ≈ 1.17 字号），按基线对齐
        lv_obj_set_pos(s_road_box, right - show, base - rh * 78 / 100);
        lv_obj_set_height(s_road_more, rh);
        uk_show(s_road_more, rw > show);
    } else {
        lv_obj_set_pos(s_road_none, right - rw, cn_top);
    }
}

static void update(const ride_state_t *s)
{
    shift_chip_update(s_chip, s);
    bk_ring_set(&s_ring, s);
    bool nav = s->phone_connected && s->nav_active;
    bool ok = uk_speed_ok(s), csc = s->csc_connected;
    int hz = bk_zone(s->has_hr, s->hr_zone), pz = bk_zone(s->has_power, s->power_zone);
    uk_show(s_ride, !nav);
    uk_show(s_nav, nav);
    status_set(s);

    if (nav) {
        banner_set(s);
        bk_kmh(s_c4[0].num, ok, s->speed_kmh);
        // 距离、骑行时间：有过车速（轮速传感器或手机）就在累加（ble.c），同 bike_trip
        bool trip = csc || ok || s->ride_s > 0 || s->trip_km > 0;
        bk_km(s_c4[1].num, trip, s->trip_km);
        bk_dur(s_c4[2].num, trip, s->ride_s);
        uk_text(s_c4[3].num, s->has_hr ? "%d" : "--", s->hr_bpm);
        cell_zone(&s_c4[3], hz, 5);
    } else {
        bk_kmh(s_c8[0].num, ok, s->speed_kmh);
        uk_text(s_c8[1].num, csc ? "%d" : "--", (int)s->cadence_rpm);
        uk_text(s_c8[2].num, s->has_power ? "%d" : "--", s->power_w);
        uk_text(s_c8[3].num, s->has_hr ? "%d" : "--", s->hr_bpm);
        cell_zone(&s_c8[2], pz, 5);
        cell_zone(&s_c8[3], hz, 5);
        // 坡度：5 秒没更新是「--」；只有 GPS 的粗略值灰字、底线中性灰（同 bike_grid）；好的值底线和数字是坡度色
        float g = climb_view_grade(s, uk_now_ms);
        bool gok = !isnan(g), fine = gok && s->grade_q >= 2;
        if (gok) uk_text(s_c8[4].num, "%d", (int)lroundf(g));
        else uk_text(s_c8[4].num, "--");
        uk_color(s_c8[4].num, fine ? bk_grade_rgb(g) : gok ? BK_N_FG2 : BK_N_NUM);
        lv_obj_set_style_border_color(s_c8[4].card, lv_color_hex(fine ? bk_grade_rgb(g) : C_LINE), 0);
        uk_text(s_c8[5].num, uk_gps_ok(s) && s->asc_m >= 0 ? "%d" : "--", s->asc_m);
        bk_km(s_c8[6].num, s->csc_connected || uk_speed_ok(s) || s->ride_s > 0 || s->trip_km > 0, s->trip_km);   // 距离：有过车速就在累加，同 bike_trip
        bk_bal(s_c8[7].num, s);
        // 功率平衡来自功率计：功率计连着却没有平衡数据，按 OpenRide「源在但没数据」格名标黄
        uk_color(s_c8[7].name, s->has_power && !s->power_bal ? BK_N_WARN_TXT : BK_N_FG2);
    }
    uk_alert_set(s_alert, nav && uk_nav_stale(s) ? "数据中断" : NULL);
}

const dial_t dial_bike_cards = {"cards", create, update, NULL, NULL, DIAL_MAIN, .own_stale = true};
