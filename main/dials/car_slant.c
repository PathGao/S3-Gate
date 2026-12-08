// 汽车 · 斜刻度滚轮车速：左侧一段偏心刻度弧，弧外是上下滚动的车速数字带（橙色短指针指当前值，
// 上大下小、0–180 循环，离指针越远越暗），中央大号车速，上方档位和温度，右侧时间小框，下方胎压和续航。
// 外圈暗灰装饰环和屏幕同心，刻度弧偏右 21 px。
// 没有的数据（胎压，以及没有数据时的档位、续航）显示「--」，位置照留。温度是车内温度（估算，has_cabin）。
#include <math.h>
#include <time.h>
#include "uk.h"
#include "app.h"
#include "sys.h"
static lv_obj_t *s_gear, *s_range;

#define C_BG      0x08080C
#define C_RING    0x1C1C22
#define C_TICK    0xC4C4D0
#define C_SPEED   0xD6D6E2
#define C_WHITE   0xCECED8
#define C_PTR0    0x4A3220
#define C_PTR1    0xC09C7C
#define C_BOX     0x08061C
#define C_BOXLINE 0x2A2848
#define C_CAR     0xB04446
#define C_CARIN   0x1A0608
#define C_CARSIDE 0x3A161E

enum {
    ARC_CX = 254, ARC_CY = 235, ARC_R = 153,   // 刻度弧（外沿）
    TAPE_CY = 245, TAPE_R = 186,               // 数字带：中心在这个圆上
    TAPE_Y0 = 225, TAPE_PITCH = 30,            // 当前值那一行、行距
    TAPE_UP = 3, TAPE_DOWN = 4,                // 当前值上面 3 行、下面 4 行
    SPEED_MAX = 180
};

static const uint32_t s_tape_color[TAPE_UP + 1 + TAPE_DOWN] = {
    0x545458, 0x828189, 0xB4B4BA, 0xE0E0E6, 0xBCBBC2, 0x89888F, 0x4C4B53, 0x1A1A20,
};

static lv_obj_t *s_tape[TAPE_UP + 1 + TAPE_DOWN];
static lv_obj_t *s_speed, *s_time, *s_cabin;

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *font, uint32_t color, int x, int y, const char *text)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(label, text);
    return label;
}

// 左对齐或右对齐的文字：(x, y) 是左沿（或右沿）和竖直中心
static lv_obj_t *text_edge(lv_obj_t *p, const lv_font_t *font, uint32_t color, int x, int y, bool right,
                           int width, const char *text)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_width(label, width);
    lv_obj_set_style_text_align(label, right ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT, 0);
    lv_label_set_text(label, text);
    int h = lv_font_get_line_height(font);
    lv_obj_set_pos(label, right ? x - width : x, y - h / 2);
    return label;
}

// 只许等比缩放 90%–110%
static void scale_text(lv_obj_t *label, int scale)
{
    lv_obj_set_style_transform_pivot_x(label, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(label, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(label, LV_CLAMP(231, scale, 281), 0);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_CENTER, 0, 0);

    // 外圈暗灰装饰环（右半圈）
    lv_obj_t *ring = uk_arc(p, 193, 8, -92, 187, C_RING, C_RING);
    lv_obj_set_style_arc_rounded(ring, false, LV_PART_MAIN);

    // 偏心刻度弧：细线 + 向内短刻度，每 6.73° 一根长的、中间三根点状短的，184° 那根正对当前值
    lv_obj_t *line = uk_arc(p, ARC_R, 1, 121, 126, C_TICK, C_TICK);
    lv_obj_set_style_arc_rounded(line, false, LV_PART_MAIN);
    lv_obj_align(line, LV_ALIGN_CENTER, ARC_CX - UK_C, ARC_CY - UK_C);
    lv_obj_t *ticks = uk_ticks(p, ARC_R, 123, 121, 72, 4, 3, 10, 2, 3, C_TICK, C_TICK, -1, 0);
    lv_obj_align(ticks, LV_ALIGN_CENTER, ARC_CX - UK_C, ARC_CY - UK_C);

    // 橙色指针：从刻度内侧往里，左暗右亮
    lv_obj_t *ptr = uk_box(p, 24, 4, 1, C_PTR0, 0, LV_ALIGN_TOP_LEFT, 119, TAPE_Y0 - 1);
    lv_obj_set_style_bg_grad_color(ptr, lv_color_hex(C_PTR1), 0);
    lv_obj_set_style_bg_grad_dir(ptr, LV_GRAD_DIR_HOR, 0);

    // 数字带
    for (int i = 0; i < TAPE_UP + 1 + TAPE_DOWN; i++) {
        int y = TAPE_Y0 + (i - TAPE_UP) * TAPE_PITCH;
        int dy = y - TAPE_CY;
        int x = ARC_CX - (int)lroundf(sqrtf((float)(TAPE_R * TAPE_R - dy * dy)));
        s_tape[i] = text_at(p, &font_cn_32, s_tape_color[i], x, y, "");
    }

    // 档位、温度
    s_gear = text_at(p, &font_mb_56, C_SPEED, 274, 106, "--");
    scale_text(s_gear, 281);
    s_cabin = text_edge(p, &font_cnb_24, C_WHITE, 308, 125, false, 80, "--°C");

    // 车速
    s_speed = text_at(p, &font_num_96, C_SPEED, 251, 233, "--");
    scale_text(s_speed, 241);

    // 时间小框
    uk_box(p, 96, 43, 0, C_BOX, C_BOXLINE, LV_ALIGN_TOP_LEFT, 330, 225);
    s_time = text_at(p, &font_cnb_24, C_WHITE, 380, 245, "--:--");

    // 胎压：左列右对齐，右列左对齐，中间车身俯视
    text_edge(p, &font_cnb_24, C_WHITE, 221, 316, true, 60, "--");
    text_edge(p, &font_cnb_24, C_WHITE, 221, 345, true, 60, "--");
    text_edge(p, &font_cnb_24, C_WHITE, 270, 316, false, 60, "--");
    text_edge(p, &font_cnb_24, C_WHITE, 270, 345, false, 60, "--");
    uk_box(p, 32, 48, 13, C_CARIN, 0, LV_ALIGN_TOP_LEFT, 232, 306);
    lv_obj_t *car = lv_obj_get_child(p, lv_obj_get_child_count(p) - 1);
    lv_obj_set_style_border_color(car, lv_color_hex(C_CAR), 0);
    lv_obj_set_style_border_width(car, 4, 0);
    // 车身两侧中段是暗红，只有车头车尾亮
    uk_box(p, 4, 20, 0, C_CARSIDE, 0, LV_ALIGN_TOP_LEFT, 232, 320);
    uk_box(p, 4, 20, 0, C_CARSIDE, 0, LV_ALIGN_TOP_LEFT, 260, 320);

    // 续航
    s_range = text_at(p, &font_cnb_24, C_WHITE, 242, 389, "--km");
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    // 续航 km，没有数据「--km」
    if (s->range_km >= 0) uk_text(s_range, "%dkm", s->range_km);
    else uk_text(s_range, "--km");
    // 车内温度：板上 IMU 片上温度减偏移的估算值（设置键 ctof），没有时「--」
    int cabin = 0;
    if (ride_cabin_c(s, &cabin)) uk_text(s_cabin, "%d°C", cabin);
    else uk_text(s_cabin, "--°C");
    struct tm now;
    if (sys_clock(&now)) uk_text(s_time, "%02d:%02d", now.tm_hour, now.tm_min);
    else uk_text(s_time, "--:--");

    bool ok = uk_speed_ok(s);
    int v = ok ? LV_CLAMP(0, uk_speed(s), 999) : 0;
    uk_text(s_speed, ok ? "%d" : "--", v);
    for (int i = 0; i < TAPE_UP + 1 + TAPE_DOWN; i++) {
        if (!ok) {
            uk_text(s_tape[i], i == TAPE_UP ? "--" : "");
            continue;
        }
        int t = ((LV_MIN(v, SPEED_MAX) + TAPE_UP - i) % (SPEED_MAX + 1) + SPEED_MAX + 1) % (SPEED_MAX + 1);
        uk_text(s_tape[i], "%d", t);
    }
}

const dial_t dial_car_slant = {"slant", create, update, NULL, NULL, DIAL_MAIN};
