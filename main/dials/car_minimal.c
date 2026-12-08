// 汽车 · 极简车速底弧：顶部时间，中央大号车速，下面档位位，底部一段蓝弧（油量/电量，D10 选 O2）和续航。
#include <time.h>
#include "uk.h"
#include "app.h"
#include "sys.h"
static lv_obj_t *s_gear, *s_gear_box;

#define C_BG     0x0A0A0C
#define C_WHITE  0xF0E4EE
#define C_GREY   0x6E6C66
#define C_KM     0x7A777A
#define C_RED    0x8B162F
#define C_BLUE   0x182C9A
#define C_BLUE_OFF 0x12163A   // 蓝弧没亮的那段
#define C_RED_OFF  0x5A0E1F   // 没有档位时的暗红空框

static lv_obj_t *s_time, *s_speed, *s_fuel, *s_range;

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *font, uint32_t color, int x, int y, const char *text)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(label, text);
    return label;
}

static void scale_text(lv_obj_t *label, int scale)
{
    lv_obj_set_style_transform_pivot_x(label, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(label, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(label, LV_CLAMP(231, scale, 281), 0);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_CENTER, 0, 0);
    // 底部蓝弧跟油量/电量百分比走：从左端往右亮，没亮的一段暗蓝，没数据整段暗
    s_fuel = uk_arc(p, 198, 10, 38, 106, C_BLUE_OFF, C_BLUE);
    lv_arc_set_mode(s_fuel, LV_ARC_MODE_REVERSE);
    lv_obj_set_style_arc_rounded(s_fuel, true, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(s_fuel, true, LV_PART_INDICATOR);

    s_time = text_at(p, &font_cn_24, C_GREY, 233, 32, "--:--");
    s_speed = text_at(p, &font_num_150, C_WHITE, 233, 225, "--");
    scale_text(s_speed, 264);
    // 档位（D68 O1）：车速下面一个红色圆头数码字，中心 (226, 343)，外廓约 28×50。
    // 没有档位时画同样大小的暗红空框，有档位时在同一位置显示 P/R/N/D 或 1–9
    s_gear_box = uk_box(p, 28, 50, 12, 0, C_RED_OFF, LV_ALIGN_CENTER, 226 - UK_C, 343 - UK_C);
    lv_obj_set_style_bg_opa(s_gear_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_gear_box, 4, 0);
    s_gear = text_at(p, &font_num_64, C_RED, 226, 343, "");
    s_range = text_at(p, &font_mm_21, C_KM, 233, 400, "--km");   // 续航，没有数据显示「--km」。字高：数字 15、m 10~11 px，基线 y≈407
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据画暗红空框
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "%s", "");
    uk_show(s_gear, s->gear != 0);
    uk_show(s_gear_box, s->gear == 0);
    struct tm now;
    if (sys_clock(&now)) uk_text(s_time, "%d:%02d", now.tm_hour, now.tm_min);
    else uk_text(s_time, "--:--");
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
    bool fuel = s->obd_connected && s->has_fuel;
    uk_arc_set(s_fuel, fuel ? LV_CLAMP(0, s->fuel_pct, 100) * 10 : 0);
    if (s->range_km >= 0) uk_text(s_range, "%dkm", s->range_km);
    else uk_text(s_range, "--km");
}

const dial_t dial_car_minimal = {"minimal", create, update, NULL, NULL, DIAL_MAIN};
