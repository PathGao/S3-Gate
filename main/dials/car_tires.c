// 汽车 · 胎压车身俯视
// 顶上「胎压」和一道红短线，中间车身底盘俯视图，四角四个胎压，底部电池温度。
// 车身底盘是带阴影的立体渲染图，不是简单线框：需要底图，先留空。
// 胎压和电池温度 ride_state 里都没有，显示「--」，位置照留。
#include "uk.h"
#include "app.h"

#define C_BG    0x000000
#define C_TXT   0xB2A4BA   // 淡紫灰字
#define C_RED   0xEA5B51

enum { FX = 110, FY = 184, RX = 155, RY = 297 };   // 前轮、后轮读数中心（相对屏心 x 偏移，绝对 y）

static lv_obj_t *s_tire[4], *s_temp;   // 左前、右前、左后、右后

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *f, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, C_TXT, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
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
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);

    lv_obj_t *title = text_at(p, &font_cn_32, UK_C + 1, 93, "胎压");
    lv_obj_set_style_text_letter_space(title, 3, 0);
    uk_box(p, 18, 5, 2, C_RED, 0, LV_ALIGN_TOP_LEFT, UK_C + 1 - 9, 119);

    // 车身底盘俯视图：需要底图，这里留空

    static const int dx[4] = {-FX, FX, -RX, RX}, y[4] = {FY, FY, RY, RY};
    for (int i = 0; i < 4; i++) {
        s_tire[i] = text_at(p, &font_cn_32, UK_C + dx[i], y[i], "--");
        scale_text(s_tire[i], 231);
    }

    text_at(p, &font_cn_24, 189, 390, "电池");
    // 温度左对齐在 239，变长往右长
    s_temp = uk_label(p, &font_cn_32, C_TXT, LV_ALIGN_TOP_LEFT, 239, 370);
    lv_obj_set_style_text_align(s_temp, LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_style_transform_pivot_x(s_temp, 0, 0);
    lv_obj_set_style_transform_pivot_y(s_temp, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(s_temp, 231, 0);
    lv_label_set_text(s_temp, "--°C");
}

static void update(const ride_state_t *s)
{
    (void)s;
#ifdef TIRES_TEST   // 量字号用：填一组固定的数
    static const char *const v[4] = {"3.0", "2.9", "2.9", "2.9"};
    for (int i = 0; i < 4; i++) uk_text(s_tire[i], "%s", v[i]);
    uk_text(s_temp, "32°C");
#else
    for (int i = 0; i < 4; i++) uk_text(s_tire[i], "--");
    uk_text(s_temp, "--°C");
#endif
}

const dial_t dial_car_tires = {"tires", create, update, NULL};
