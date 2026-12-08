// 摩托 / 汽车 · 座舱地图：整屏暗色地图（车头朝上，蓝路线、蓝车标），左边大号白色车速，右边一张深色转向卡
// （箭头、距离、动作），顶部电量，左下档位，底部一行剩余里程和到达时刻。照用户给的一张圆屏座舱概念图做，只留我们有数据的项：
//   顶部：汽车是 OBD 油量 / 电量（fuel_pct）加续航（range_km，填了油箱才有）；摩托是仪表自己的电池（sys_batt_pct），没有续航那行。
//   档位：只有汽车，OBD 给了才显示（gear）；摩托没有档位，不画。
//   底部：原图是平均电耗，我们没有这项，换成导航的剩余里程和到达时刻（不在导航时不显示）。
//   原图顶部左边的绿色灯光图标没有数据来源，删掉。
// 转向卡只在导航时显示。没有底图时整屏是地图底色。
// 原图上下有压暗的渐变，屏幕是 RGB565，这么暗的颜色渐变只有两三级、看得出一道道色带，所以不做。
#include <math.h>
#include "uk.h"
#include "uk_map.h"
#include "app.h"

#define C_BG      0x15171B   // 地图没覆盖到的地方
#define C_BLOCK   0x1D2026   // 底图：街区
#define C_ROAD    0x3A3F48   //       道路
#define C_GREEN   0x1C2723   //       绿地
#define C_WATER   0x18212E   //       水面
#define C_ROUTE   0x2F7DFF   // 路线
#define C_EDGE    0x0F2F6E   // 路线描边
#define C_CARD    0x2A2D33   // 转向卡
#define C_TEXT    0xF4F5F7
#define C_SUB     0xC9CCD2
#define C_BATT    0x3BD13B   // 电量条
#define C_BATT_LO 0xFF5A4A   // 电量 ≤ 15%
#define C_BATT_D  0x2A2D33

enum {
    CAR_X = 237, CAR_Y = 334,          // 本车
    BATT_Y = 40,                       // 顶部电量条
    PCT_Y = 60, RANGE_Y = 88,          // 百分数、续航
    SPD_R = 212, SPD_Y = 186,          // 车速数字右边、顶边
    CARD_X = 306, CARD_Y = 238, CARD_W = 94, CARD_H = 128,
    GEAR_X = 80, GEAR_Y = 352,
    TRIP_Y = 404,
};

static const uk_map_ovl_t OVL = UK_OVL_DARK(0x3A4A5C, 0xF2F2F2);
static const uk_map_style_t MAP = {0, 0, UK_W, UK_W, 0, CAR_X, CAR_Y, 1.0f, {C_BLOCK, C_ROAD, C_GREEN, C_WATER}, C_BG,
                                   C_ROUTE, C_EDGE, 0, 10, 2, false, false,
                                   .bld_roof = 0x2A2F37, .bld_side = 0x14171B, .ovl = &OVL};

static bool s_car_mode;   // true = 汽车版
static lv_obj_t *s_map, *s_car, *s_batt, *s_pct, *s_range, *s_spd, *s_unit, *s_card, *s_arrow, *s_dist, *s_act,
    *s_gear, *s_trip;

static void create_common(lv_obj_t *p, bool car)
{
    s_car_mode = car;
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    s_map = uk_map(p, &MAP);
    s_car = uk_map_car(p, CAR_X, CAR_Y, 13, C_ROUTE);

    s_batt = uk_batt(p, UK_BATT_LINE, 34, 15, C_BATT, C_BATT_D);
    lv_obj_align(s_batt, LV_ALIGN_TOP_MID, 0, BATT_Y);
    s_pct = uk_label(p, &font_cn_24, C_TEXT, LV_ALIGN_TOP_MID, 0, PCT_Y);
    s_range = car ? uk_label(p, &font_cn_20, C_SUB, LV_ALIGN_TOP_MID, 0, RANGE_Y) : NULL;

    s_spd = uk_label(p, &font_smd_88, C_TEXT, LV_ALIGN_TOP_LEFT, 0, SPD_Y);
    s_unit = uk_label(p, &font_cn_24, C_TEXT, LV_ALIGN_TOP_LEFT, SPD_R + 6, 0);
    lv_label_set_text(s_unit, "km/h");

    s_card = uk_box(p, CARD_W, CARD_H, 12, C_CARD, 0, LV_ALIGN_TOP_LEFT, CARD_X, CARD_Y);
    lv_obj_set_style_bg_opa(s_card, LV_OPA_90, 0);
    s_arrow = uk_arrow(s_card, 46, 52, 1.0f);
    lv_obj_align(s_arrow, LV_ALIGN_TOP_MID, 0, 12);
    s_dist = uk_label(s_card, &font_cn_24, C_TEXT, LV_ALIGN_TOP_MID, 0, 70);
    s_act = uk_label(s_card, &font_cn_20, C_TEXT, LV_ALIGN_TOP_MID, 0, 98);

    s_gear = car ? uk_label(p, &font_cn_32, C_TEXT, LV_ALIGN_TOP_LEFT, GEAR_X, GEAR_Y) : NULL;
    s_trip = uk_label(p, &font_cn_20, C_TEXT, LV_ALIGN_TOP_MID, 0, TRIP_Y);
}

static void create_moto(lv_obj_t *p) { create_common(p, false); }
static void create_car(lv_obj_t *p) { create_common(p, true); }

static void update(const ride_state_t *s)
{
    uk_show(s_car, uk_map_update(s_map, s) != 0);

    // 顶部电量：汽车用 OBD 油量 / 电量，摩托用仪表电池
    bool has = s_car_mode ? s->has_fuel : s->sys_batt;
    int pct = s_car_mode ? s->fuel_pct : s->sys_batt_pct;
    uk_batt_set(s_batt, has ? pct : 0);
    uk_batt_color(s_batt, has && pct <= 15 ? C_BATT_LO : C_BATT, C_BATT_D);
    if (has) uk_text(s_pct, "%d%%", pct);
    else uk_text(s_pct, "--%%");
    if (s_range) {
        uk_show(s_range, s->has_range);
        if (s->has_range) uk_text(s_range, "%d km", s->range_km);
    }

    // 车速：数字右对齐到 SPD_R，单位贴在数字右下
    if (uk_speed_ok(s)) uk_text(s_spd, "%d", uk_speed(s));
    else uk_text(s_spd, "--");
    lv_obj_update_layout(s_spd);
    lv_obj_set_pos(s_spd, SPD_R - lv_obj_get_width(s_spd), SPD_Y);
    // 单位和数字同一条基线
    int base = SPD_Y + font_smd_88.line_height - font_smd_88.base_line;
    lv_obj_set_pos(s_unit, SPD_R + 6, base - (font_cn_24.line_height - font_cn_24.base_line));

    // 转向卡：导航时才有
    bool nav = s->nav_active && s->nav_dir != 'A';
    uk_show(s_card, nav);
    if (nav) {
        int deg = 0;
        uk_arrow_set(s_arrow, uk_nav_arrow(s, &deg), deg, C_TEXT, C_TEXT);
        char num[12];
        const char *unit;
        uk_dist(s->nav_dist_m, num, sizeof num, &unit);
        uk_text(s_dist, "%s %s", num, unit);
        uk_text(s_act, "%s", uk_nav_action(s));
    }

    if (s_gear) {
        uk_show(s_gear, s->obd_connected && s->gear);
        if (s->gear) uk_text(s_gear, "%c", s->gear);
    }

    bool trip = s->nav_active && s->trip_on && !s->map_clean;
    uk_show(s_trip, trip);
    if (trip) {
        char eta[8], rm[16];
        uk_trip_text(s, eta, sizeof eta, rm, sizeof rm);
        uk_text(s_trip, "%s · %s 到达", rm, eta);
    }
}

const dial_t dial_moto_cockpit = {"cockpit", create_moto, update, NULL, NULL, DIAL_MAIN, NULL, 0};
const dial_t dial_car_cockpit = {"cockpit", create_car, update, NULL, NULL, DIAL_MAIN, NULL, 0};
