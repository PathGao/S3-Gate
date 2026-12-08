// 汽车 · 白盘大字车速
#include <math.h>
#include "uk.h"
#include "app.h"
static lv_obj_t *s_gear;

#define BG        0xCCC8CF
#define TXT       0x171318
#define GREY      0x58515A
#define ARC_DARK  0x14171B
#define TICK      0x8E848D
#define FAINT     0xC3BAC4
#define RED_TICK  0x9F687C
#define RED_TRACK 0xBC9DAB
#define LIVE      0x1F9F4F   // 「实时」在线绿点
#define GEAR_BG   0xD6C4C5

enum {
    ARC_RADIUS = 223, ARC_WIDTH = 15, RED_RADIUS = 217, RED_WIDTH = 16,
    RED_START = 353, RED_END = 403,
    SCALE_START = 168, SCALE_SWEEP = 202, SCALE_STEPS = 30,
    ARC_START = SCALE_START - SCALE_SWEEP / 6,
    ARC_SWEEP = SCALE_START + SCALE_SWEEP - ARC_START,
    MAX_RPM = 7000
};

static lv_obj_t *s_rpm_arc, *s_speed, *s_rpm, *s_temp, *s_volt, *s_batt, *s_thr;

static lv_obj_t *label_at(lv_obj_t *p, const lv_font_t *font, uint32_t color,
                          int x, int y, const char *text)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(label, text);
    return label;
}

// 字不许非等比压窄或拉宽，等比也只许 90%–110%。
static void scale_label(lv_obj_t *label, int scale)
{
    lv_obj_set_style_transform_pivot_x(label, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(label, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(label, LV_CLAMP(231, scale, 281), 0);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, BG, 0, LV_ALIGN_CENTER, 0, 0);
    lv_obj_t *red_track = uk_arc(p, RED_RADIUS, RED_WIDTH, RED_START, RED_END - RED_START,
                                RED_TRACK, RED_TRACK);
    lv_obj_set_style_arc_rounded(red_track, false, LV_PART_MAIN);
    s_rpm_arc = uk_arc(p, ARC_RADIUS, ARC_WIDTH, ARC_START, ARC_SWEEP, 0, ARC_DARK);
    lv_obj_set_style_arc_rounded(s_rpm_arc, false, LV_PART_INDICATOR);
    uk_ticks(p, 186, SCALE_START, SCALE_SWEEP, SCALE_STEPS, 5, 7, 16,
             1, 2, FAINT, TICK, 26, RED_TICK);
    // 编号字形在行框里偏上，整圈下移 3 px 才和刻度对正。
    static const char *const n[] = {"1", "2", "3", "4", "5", "6"};
    for (int i = 0; i < 6; i++) {
        float a = (SCALE_START + SCALE_SWEEP * i / 6.0f) * 3.14159265f / 180.0f;
        label_at(p, &font_cnb_14, TXT, UK_C + (int)lroundf(159 * cosf(a)),
                 UK_C + 3 + (int)lroundf(159 * sinf(a)), n[i]);
    }
    label_at(p, &font_cnb_14, RED_TICK, 388, 262, "7");

    label_at(p, &font_cnm_14, GREY, 170, 101, "油门");
    s_thr = label_at(p, &font_cnb_14, TXT, 268, 101, "--%");   // 油门开度（PID 0x11）
    scale_label(s_thr, 281);
    label_at(p, &font_cn_12, GREY, 384, 149, "转速");

    s_speed = label_at(p, &font_rcbi_130, TXT, 228, 182, "--");
    lv_obj_t *unit = label_at(p, &font_cnm_14, GREY, 230, 258, "KM/H");
    lv_obj_set_style_text_letter_space(unit, 8, 0);
    scale_label(unit, 231);

    uk_box(p, 80, 90, 4, GEAR_BG, 0, LV_ALIGN_CENTER, 122 - UK_C, 347 - UK_C);
    s_gear = label_at(p, &font_mb_44, TXT, 122, 338, "--");
    s_rpm = label_at(p, &font_rcbi_46, TXT, 231, 331, "--");
    lv_obj_set_width(s_rpm, 112);
    lv_label_set_long_mode(s_rpm, LV_LABEL_LONG_MODE_CLIP);

    // 转速和水温列各有固定宽度，四位转速与三位水温同时出现时也保持净距。
    // 水温数字是直立的 Roboto Condensed Bold，度号用大一号的 Montserrat Bold。
    s_temp = uk_numunit(p, &font_rc_40, &font_mb_44, TXT, TXT,
                        LV_ALIGN_CENTER, 335 - UK_C, 327 - UK_C);
    lv_obj_set_width(s_temp, 92);
    lv_obj_set_style_pad_column(s_temp, 3, 0);
    scale_label(lv_obj_get_child(s_temp, 0), 281);

    scale_label(label_at(p, &font_cn_14, GREY, 123, 383, "档位"), 281);
    scale_label(label_at(p, &font_cnb_14, GREY, 229, 379, "RPM"), 281);
    scale_label(label_at(p, &font_cn_14, GREY, 336, 374, "水温"), 268);

    // 底行两组按各自中心对称于表盘中心（±48 px），共用中线 y≈427.5：
    // 「实时」（CJK 字形底比数字基线低约 1.5 px）、电压数字、圆点、电池框四者垂直中心对齐。
    uk_dot(p, 3, LIVE, LV_ALIGN_CENTER, 160 - UK_C, 428 - UK_C);
    scale_label(label_at(p, &font_cnb_14, TXT, 198, 429, "实时"), 281);

    // 汽车蓄电池（公共画法）14×11，左上角 (248,422)，中心 (255,427.5)，宽度和占位一样，两组对称不变
    s_batt = uk_batt(p, UK_BATT_LINE | UK_BATT_POSTS, 14, 11, TXT, UK_BATT_NO_DIM);
    lv_obj_align(s_batt, LV_ALIGN_TOP_LEFT, 248, 422);
    s_volt = label_at(p, &font_mb_20, TXT, 293, 428, "--");
    scale_label(s_volt, 231);
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    // OBD 各项按自己的 has_ 标志显示：车不支持的那项「--」，弧不走
    bool obd = s->obd_connected;
    bool has_rpm = obd && s->has_rpm, has_cool = obd && s->has_coolant, has_bv = obd && s->has_batt_v;
    uk_batt_set(s_batt, uk_batt_pct_12v(has_bv, s->batt_v));
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
    int rpm = has_rpm ? LV_CLAMP(0, s->rpm, MAX_RPM) : 0;
    uk_arc_set(s_rpm_arc, rpm * 1000 / MAX_RPM);
    if (has_rpm) uk_text(s_rpm, "%d", s->rpm);
    else uk_text(s_rpm, "--");
    if (has_cool) {
        char temperature[16];
        snprintf(temperature, sizeof temperature, "%d", s->coolant_c);
        uk_numunit_set(s_temp, temperature, "°");
    } else {
        uk_numunit_set(s_temp, "--", "");
    }
    if (has_bv) uk_text(s_volt, "%.1fV", s->batt_v);
    else uk_text(s_volt, "--");
    if (obd && s->has_throttle) uk_text(s_thr, "%d%%", LV_CLAMP(0, s->throttle_pct, 100));
    else uk_text(s_thr, "--%%");
}

const dial_t dial_car_white = {"white", create, update, NULL, NULL, DIAL_MAIN};
