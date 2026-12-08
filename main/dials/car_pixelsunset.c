// 汽车 · 像素夕阳：像素夕阳海边插画底（需要底图，这里先用同色调的天空渐变占位），
// 上方三位像素字车速（带右下阴影），下面一行「水温 . 档位 . 电压」像素小字，底部深色胶囊里状态和电压。
#include "uk.h"
#include "app.h"

#define DIGIT      0xFAFCF6
#define SHADOW     0x4C3E90
#define SUB        0xFFE6F0
#define PILL       0x06024E
#define CYAN       0x70F8FC
#define BATT_GREEN 0x40FFA0
#define VOLT       0xF0F8FF

// 占位天空：自上而下几段两色渐变，颜色按高度分段
typedef struct { int y0, y1; uint32_t c0, c1; } band_t;
static const band_t SKY[] = {
    {0, 100, 0x161EE6, 0x8E62F0},
    {100, 160, 0x8E62F0, 0xEC88E8},
    {160, 205, 0xEC88E8, 0xF8B4B0},
    {205, 270, 0xF8B4B0, 0xFAE2B4},
    {270, 330, 0xF0B8D8, 0xD884E4},
    {330, 466, 0xD884E4, 0xB070D8},
};

static lv_obj_t *s_speed, *s_speed_sh, *s_temp, *s_gear, *s_volt_sub, *s_state, *s_volt, *s_batt;

static lv_obj_t *text_tl(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_TOP_LEFT, x, y);
    lv_label_set_text(l, t);
    return l;
}

static lv_obj_t *text_c(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, t);
    return l;
}

static void create(lv_obj_t *p)
{
    for (unsigned i = 0; i < sizeof SKY / sizeof SKY[0]; i++) {
        lv_obj_t *b = uk_box(p, UK_W, SKY[i].y1 - SKY[i].y0, 0, SKY[i].c0, 0, LV_ALIGN_TOP_LEFT, 0, SKY[i].y0);
        lv_obj_set_style_bg_grad_color(b, lv_color_hex(SKY[i].c1), 0);
        lv_obj_set_style_bg_grad_dir(b, LV_GRAD_DIR_VER, 0);
    }

    // 三位像素车速：阴影是同一串字往右下错 3 px
    s_speed_sh = text_c(p, &font_p4_104, SHADOW, 239, 104, "---");
    s_speed = text_c(p, &font_p4_104, DIGIT, 236, 101, "---");

    // 水温右端贴住第一个点，三位水温往左长
    s_temp = uk_label(p, &font_p4_24, SUB, LV_ALIGN_TOP_RIGHT, 182 - UK_W, 157);
    text_c(p, &font_p4_24, SUB, 194, 168, ".");
    s_gear = text_tl(p, &font_p4_24, SUB, 205, 157, "--");
    text_c(p, &font_p4_24, SUB, 252, 168, ".");
    s_volt_sub = text_tl(p, &font_p4_24, SUB, 270, 157, "--");

    // 底部胶囊
    uk_box(p, 218, 36, 18, PILL, 0, LV_ALIGN_TOP_LEFT, 128, 399);
    uk_dot(p, 3, CYAN, LV_ALIGN_CENTER, 142 - UK_C, 418 - UK_C);
    s_state = text_c(p, &font_cnb_16, CYAN, 189, 420, "--");
    // 像素汽车蓄电池（公共画法），电量按电瓶电压
    s_batt = uk_batt(p, UK_BATT_PIXEL | UK_BATT_POSTS, 20, 16, BATT_GREEN, UK_BATT_NO_DIM);
    lv_obj_align(s_batt, LV_ALIGN_TOP_LEFT, 240, 410);
    s_volt = text_tl(p, &font_mxb_20, VOLT, 266, 412, "--");
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    uk_batt_set(s_batt, uk_batt_pct_12v(s->obd_connected, s->batt_v));
    if (uk_speed_ok(s)) {
        int v = LV_CLAMP(0, uk_speed(s), 999);
        uk_text(s_speed, "%03d", v);
        uk_text(s_speed_sh, "%03d", v);
    } else {
        uk_text(s_speed, "---");
        uk_text(s_speed_sh, "---");
    }
    if (s->obd_connected) {
        uk_text(s_temp, "%dC", s->coolant_c);
        uk_text(s_volt_sub, "%.1fV", s->batt_v);
        uk_text(s_volt, "%.1fV", s->batt_v);
        uk_text(s_state, "实时");
    } else {
        uk_text(s_temp, "--");
        uk_text(s_volt_sub, "--");
        uk_text(s_volt, "--");
        uk_text(s_state, "--");
    }
}

const dial_t dial_car_pixelsunset = {"pixelsunset", create, update, NULL, NULL, DIAL_MAIN};
