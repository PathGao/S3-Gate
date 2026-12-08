// 汽车 · 超大彩色车速：整盘只有一个粉色车速数字。盲区/转向光晕提醒没有数据，不画。
#include "uk.h"
#include "app.h"

#define C_BG    0x0B0D10
#define C_PINK  0xFA94BE

static lv_obj_t *s_speed;

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_CENTER, 0, 0);
    // 用 Montserrat ExtraBold（800）208 号，不缩放。
    s_speed = uk_label(p, &font_mxb_208, C_PINK, LV_ALIGN_CENTER, 0, 6);
    lv_label_set_text(s_speed, "--");
}

static void update(const ride_state_t *s)
{
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
}

const dial_t dial_car_bigspeed = {"bigspeed", create, update, NULL, NULL, DIAL_MAIN};
