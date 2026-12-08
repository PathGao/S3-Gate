// 自行车 · 本次骑行
// 移植自 OpenRide 码表固件的骑行结束页和分圈页：firmware/sim/screenshots/320x480/18-end-ride.png、11-laps.png。
// OpenRide 版：白底列表，每行左边格名、右边粗体数值加单位，行间暖灰细线；分圈页标题栏是近黑底白字。
// 圆屏重新排：顶部深色标题栏「本次骑行」，下面五行 距离 / 骑行时间 / 平均速度 / 最高速度 / 累计爬升，
// 每行左侧一个区间色小条，最下面一行小字当前车速。平均速度 = 里程 ÷ 骑行时间，表盘自己算。
// 里程、时长按任何车速来源累加（CSC 没连、只有手机 GPS 车速时也有）；累计爬升来自手机 #SG，5 秒没更新是「--」。
#include "bike.h"
#include "app.h"
#include "assets.h"

// 五行统一的行框：左边 68，宽 330。色条、标签、数值的对齐线不随行变，
// 只有行框两端出圆（内沿半径 225）时按圆心对称收窄那一行。
#define TRIP_X      68
#define TRIP_W      330
#define TRIP_IN_R   225
#define TRIP_BAR_X  80
#define TRIP_TXT_X  94
#define TRIP_VAL_R  390

static lv_obj_t *s_val[TRIP_N], *s_speed;

static void create(lv_obj_t *p)
{
    uk_bgimg(p, &bg_bike_trip);
    // 底图的行宽按圆边逐行变化，先整块铺白盖掉，再按统一行宽重画
    uk_box(p, UK_W, TRIP_N * TRIP_ROW, 0, 0xFFFFFF, 0, LV_ALIGN_TOP_LEFT, 0, TRIP_Y0);
    lv_label_set_text(uk_label(p, &font_cn_32, 0xFFFFFF, LV_ALIGN_TOP_MID, 0, 40), "本次骑行");

    static const char *const name[TRIP_N] = {"距离", "骑行时间", "平均速度", "最高速度", "累计爬升"};
    static const char *const unit[TRIP_N] = {"km", "", "km/h", "km/h", "m"};
    static const uint32_t zone[TRIP_N] = {0x74A8FF, 0x80D693, 0xFFE24D, 0xFF6F8A, 0xD2C2FF};
    for (int i = 0; i < TRIP_N; i++) {
        int y0 = TRIP_Y0 + i * TRIP_ROW, y1 = y0 + TRIP_ROW;
        int far = abs(y0 - UK_C) > abs(y1 - UK_C) ? y0 : y1;
        int dy = far - UK_C;
        int h = (int)sqrtf((float)(TRIP_IN_R * TRIP_IN_R - dy * dy));
        int x0 = UK_C - h > TRIP_X ? UK_C - h : TRIP_X;
        int x1 = UK_C + h < TRIP_X + TRIP_W ? UK_C + h : TRIP_X + TRIP_W;
        uk_box(p, x1 - x0, TRIP_ROW, 0, i % 2 ? 0xF6F4F0 : 0xFFFFFF, 0, LV_ALIGN_TOP_LEFT, x0, y0);
        if (i) uk_box(p, TRIP_W, 1, 0, 0xC9C4BB, 0, LV_ALIGN_TOP_LEFT, TRIP_X, y0);
        uk_box(p, 4, 22, 2, zone[i], 0, LV_ALIGN_TOP_LEFT, TRIP_BAR_X, y0 + 19);
        lv_label_set_text(uk_label(p, &font_cn_24, BK_D_FG, LV_ALIGN_TOP_LEFT, TRIP_TXT_X, y0 + 16), name[i]);
        s_val[i] = uk_numunit(p, &font_rc_40, &font_cn_24, BK_D_FG, BK_D_FG2,
                              LV_ALIGN_TOP_RIGHT, TRIP_VAL_R - UK_W, y0 + 8);
        uk_numunit_set(s_val[i], "--", unit[i]);
    }
    s_speed = uk_numunit(p, &font_rc_40, &font_cn_24, BK_D_FG, BK_D_FG2, LV_ALIGN_TOP_MID, 0,
                         TRIP_Y0 + TRIP_N * TRIP_ROW + 2);
}

static void update(const ride_state_t *s)
{
    // 有过车速（任何来源）就有行程数据；开机一直没有车速时是「--」
    bool trip = s->csc_connected || uk_speed_ok(s) || s->ride_s > 0 || s->trip_km > 0;
    char v[16];
    // 最下面一行：当前车速
    if (uk_speed_ok(s)) snprintf(v, sizeof v, "%.1f", s->speed_kmh);
    else snprintf(v, sizeof v, "--");
    uk_numunit_set(s_speed, v, "km/h");
    if (trip) {
        snprintf(v, sizeof v, s->trip_km < 100 ? "%.2f" : "%.1f", s->trip_km);
        uk_numunit_set(s_val[0], v, "km");
        snprintf(v, sizeof v, "%d:%02d:%02d", (int)(s->ride_s / 3600), (int)(s->ride_s / 60 % 60), (int)(s->ride_s % 60));
        uk_numunit_set(s_val[1], v, "");
        if (s->ride_s > 0) snprintf(v, sizeof v, "%.1f", s->trip_km * 3600 / s->ride_s);
        else snprintf(v, sizeof v, "--");
        uk_numunit_set(s_val[2], v, "km/h");
        snprintf(v, sizeof v, "%.1f", s->max_kmh);
        uk_numunit_set(s_val[3], v, "km/h");
    } else {
        uk_numunit_set(s_val[0], "--", "km");
        uk_numunit_set(s_val[1], "--:--", "");
        uk_numunit_set(s_val[2], "--", "km/h");
        uk_numunit_set(s_val[3], "--", "km/h");
    }
    if (uk_gps_ok(s) && s->asc_m >= 0) snprintf(v, sizeof v, "%d", s->asc_m);
    else snprintf(v, sizeof v, "--");
    uk_numunit_set(s_val[4], v, "m");
}

const dial_t dial_bike_trip = {"trip", create, update, NULL, NULL, DIAL_MAIN};
