// 汽车 · 红色光锥：顶部档位，中间大号车速，左边时间、右边温度，四个小读数，底部油量百分比。
// 插画背景（红色几何背景、光锥、人物剪影、舞台光圈）需要底图，这里先用红色渐变占位。
// 四个小读数没有数据，显示「--」；档位没有数据时也是「--」。温度是车内温度（估算，has_cabin）。
#include "uk.h"
#include "app.h"
#include "sys.h"
static lv_obj_t *s_gear;

#define C_TOP   0x1E1418   // 顶部暗色
#define C_RED   0xC8140A   // 下半红色
#define C_RING  0x8C6C88   // 外圈淡紫
#define C_BAR   0x4E4854   // 两根灰竖条
#define C_TXT   0xDEDEFA   // 白字（偏蓝）
#define C_FUEL  0xD0782A   // 底部油量橙
#define C_PCT   0xCC3C10   // 「%」暗橙，几乎融进红底

static lv_obj_t *s_speed, *s_time, *s_fuel, *s_cabin;

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, t);
    return l;
}

// 等比缩放只许 90%–110%
static void scale_text(lv_obj_t *l, int scale)
{
    lv_obj_set_style_transform_pivot_x(l, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(l, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(l, LV_CLAMP(231, scale, 281), 0);
}

static void create(lv_obj_t *p)
{
    // 底图占位：上暗下红
    lv_obj_t *bg = uk_box(p, UK_W, UK_W, 0, C_TOP, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_grad_color(bg, lv_color_hex(C_RED), 0);
    lv_obj_set_style_bg_grad_dir(bg, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_stop(bg, 90, 0);
    lv_obj_set_style_bg_grad_stop(bg, 125, 0);

    // 底部 65°–120° 被插画的红色地面盖住，外圈不画
    lv_obj_t *ring = uk_arc(p, UK_C, 11, 120, 305, C_RING, C_RING);
    lv_obj_set_style_arc_rounded(ring, false, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(ring, false, LV_PART_INDICATOR);

    uk_box(p, 11, 67, 5, C_BAR, 0, LV_ALIGN_TOP_LEFT, 65, 139);
    uk_box(p, 11, 62, 5, C_BAR, 0, LV_ALIGN_TOP_LEFT, 395, 155);

    s_gear = text_at(p, &font_ssm_72, C_TXT, 240, 68, "--");   // 档位
    s_speed = text_at(p, &font_smd_122, C_TXT, 235, 175, "--");
    scale_text(s_speed, 269);   // 105%
    lv_obj_t *u = text_at(p, &font_cn_20, C_TXT, 233, 236, "km/h");
    lv_obj_set_style_text_letter_space(u, 1, 0);
    scale_text(u, 230);

    s_time = text_at(p, &font_cn_32, C_TXT, 68, 236, "--:--");
    scale_text(s_time, 230);
    lv_obj_t *t = s_cabin = text_at(p, &font_cn_32, C_TXT, 388, 236, "--");   // 车内温度
    scale_text(t, 230);
    scale_text(text_at(p, &font_cn_20, C_TXT, 410, 238, "°C"), 230);

    text_at(p, &font_cn_20, C_TXT, 66, 284, "--");
    text_at(p, &font_cn_20, C_TXT, 82, 323, "--");
    text_at(p, &font_cn_20, C_TXT, 396, 298, "--");
    text_at(p, &font_cn_20, C_TXT, 377, 338, "--");

    // 油量：数字橙色，「%」很暗
    s_fuel = uk_numunit(p, &font_cn_24, &font_cn_24, C_FUEL, C_PCT, LV_ALIGN_CENTER, 225 - UK_C, 454 - UK_C);
    lv_obj_set_style_pad_column(s_fuel, 1, 0);
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    // 车内温度：板上 IMU 片上温度减偏移的估算值（设置键 ctof），没有时「--」
    uk_text(s_cabin, s->has_cabin ? "%d" : "--", s->cabin_c);
    bool ok = uk_speed_ok(s);
    uk_text(s_speed, ok ? "%d" : "--", ok ? uk_speed(s) : 0);

    struct tm tm;
    if (sys_clock(&tm)) uk_text(s_time, "%02d:%02d", tm.tm_hour, tm.tm_min);
    else uk_text(s_time, "--:--");

    char b[12];
    bool fuel = s->obd_connected && s->has_fuel;
    snprintf(b, sizeof b, "%d", fuel ? LV_CLAMP(0, s->fuel_pct, 100) : 0);
    uk_numunit_set(s_fuel, fuel ? b : "--", fuel ? "%" : "");
}

const dial_t dial_car_spotlight = {"spotlight", create, update, NULL, NULL, DIAL_MAIN};
