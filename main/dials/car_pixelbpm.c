// 汽车 · 白底像素 BPM：像素小人站在横线上，两侧竖条随转速起伏，中间像素大车速。
// 没有音乐节拍和油门数据，显示「--」。
#include "uk.h"
#include "app.h"
static lv_obj_t *s_gear;

#define BG        0xD1D7D5
#define INK       0x444447
#define LINE      0x555B5A
#define ANTENNA   0x6C7070
#define DOTS      0x969B99
#define CYAN      0x76D5C4
#define SALMON    0xD8B2A2
#define DASH      0x58D6CB
#define DASH_DIM  0xBEDDD3
#define PILL      0x40454C
#define BLUE      0x24A3DB
#define TXT_W     0xF2F4F6
#define RPM_TXT   0x454848
#define GEAR      0xDABEB6
#define LABEL     0xA9AEAC
#define VOLT      0x8F9492
#define SUN       0xD7DE5A
#define SUN_CORE  0x96962A

enum { BAR_BOTTOM = 188, BAR_W = 4, RPM_FULL = 2600 };

// 竖条中心 x 和转速 2600 时的高度
static const int s_bar_x[8] = {103, 114, 124, 135, 325, 337, 348, 359};
static const int s_bar_h[8] = {62, 36, 47, 61, 61, 38, 52, 62};

static lv_obj_t *s_bar[8], *s_speed, *s_rpm, *s_volt, *s_info, *s_fill;

static lv_obj_t *label_at(lv_obj_t *p, const lv_font_t *font, uint32_t color,
                          int x, int y, const char *text)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(label, text);
    return label;
}

static lv_obj_t *rect(lv_obj_t *p, int x, int y, int w, int h, uint32_t c)
{
    return uk_box(p, w, h, 0, c, 0, LV_ALIGN_TOP_LEFT, x, y);
}

// 圆周上的一小段短划（径向长 w，弧向 sweep 度），外沿半径 r
static void dash(lv_obj_t *p, int r, int w, int mid, int sweep, uint32_t c)
{
    lv_obj_t *a = uk_arc(p, r, w, mid - sweep / 2, sweep, c, c);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_MAIN);
}

// 像素小人：两根触角、横梁、阶梯状的两条腿
static void pixel_man(lv_obj_t *p)
{
    rect(p, 232, 114, 3, 3, DOTS);
    rect(p, 248, 114, 3, 3, DOTS);
    rect(p, 227, 131, 3, 13, ANTENNA);
    rect(p, 252, 131, 3, 13, ANTENNA);
    rect(p, 228, 144, 27, 5, INK);
    rect(p, 218, 149, 48, 7, INK);
    rect(p, 217, 156, 13, 4, INK);
    rect(p, 212, 160, 14, 4, INK);
    rect(p, 207, 164, 14, 5, INK);
    rect(p, 202, 169, 15, 7, INK);
    rect(p, 240, 156, 21, 7, INK);
    rect(p, 246, 163, 17, 5, INK);
    rect(p, 252, 168, 17, 3, INK);
    rect(p, 255, 171, 19, 5, INK);
    uk_dot(p, 7, SUN, LV_ALIGN_TOP_LEFT, 266, 149);
    uk_dot(p, 2, SUN_CORE, LV_ALIGN_TOP_LEFT, 271, 154);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, BG, 0, LV_ALIGN_CENTER, 0, 0);

    for (int i = 0; i < 3; i++) dash(p, 216, 23, 168 + 11 * i, 3, DASH);
    dash(p, 208, 18, 104, 3, DASH_DIM);

    for (int i = 0; i < 8; i++)
        s_bar[i] = rect(p, s_bar_x[i] - 2, BAR_BOTTOM - s_bar_h[i], BAR_W, s_bar_h[i], i < 4 ? CYAN : SALMON);

    pixel_man(p);
    rect(p, 87, 193, 290, 2, LINE);

    lv_obj_t *pill = uk_box(p, 205, 22, 4, PILL, 0, LV_ALIGN_TOP_LEFT, 128, 203);
    lv_obj_set_style_clip_corner(pill, true, 0);
    s_fill = uk_box(pill, 0, 22, 0, BLUE, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    s_info = label_at(p, &font_cnb_14, TXT_W, 233, 218, "BPM -- · 油门 --%");

    s_speed = label_at(p, &font_p5_88, INK, 232, 270, "--");
    s_rpm = label_at(p, &lv_font_montserrat_28, RPM_TXT, 217, 339, "--");
    s_gear = label_at(p, &font_mb_28, GEAR, 135, 348, "--");
    // 小字字距很松，用正字距对齐
    lv_obj_t *unit = label_at(p, &font_cnb_10, LABEL, 217, 367, "RPM");
    lv_obj_set_style_text_letter_space(unit, 5, 0);

    s_volt = label_at(p, &font_cn_12, VOLT, 281, 425, "--");
    lv_obj_set_style_text_letter_space(s_volt, 2, 0);
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    bool obd = s->obd_connected;
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
    // 没有油门数据：进度条空着
    lv_obj_set_width(s_fill, 0);
    int rpm = obd ? LV_CLAMP(0, s->rpm, 8000) : 0;
    for (int i = 0; i < 8; i++) {
        int h = s_bar_h[i] * LV_MIN(rpm, RPM_FULL * 5 / 4) / RPM_FULL;
        if (h < 2) h = 2;
        lv_obj_set_pos(s_bar[i], s_bar_x[i] - 2, BAR_BOTTOM - h);
        lv_obj_set_height(s_bar[i], h);
    }
    if (obd) {
        uk_text(s_rpm, "%d", s->rpm);
        uk_text(s_volt, "%.1fV", s->batt_v);
    } else {
        uk_text(s_rpm, "--");
        uk_text(s_volt, "--");
    }
}

const dial_t dial_car_pixelbpm = {"pixelbpm", create, update, NULL, NULL, DIAL_MAIN};
