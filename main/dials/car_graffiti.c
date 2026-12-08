// 汽车 · 涂鸦 KM/H：米色笔刷大字「KM/H」垫底，白色粗体车速压在上面，下面一行 P R N D。
// 笔刷字需要底图，先用粗圆头线段描出同样的笔画顶上。当前档位的字母亮白，其余暗灰；手动挡数字档按 D 亮；没有档位数据时四个都暗灰。
#include <math.h>
#include "uk.h"
#include "app.h"

#define C_BG     0x0D0C12
#define C_WHITE  0xFFFFFF
#define C_BEIGE  0xC9B290
#define C_GEAR   0xA8A6AC

enum { SHADOW = 7 };

static lv_obj_t *s_speed, *s_shadow, *s_gear[4];

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, t);
    return l;
}

// 等比缩放只许 90%–110%
static lv_obj_t *scale_text(lv_obj_t *l, int scale)
{
    lv_obj_set_style_transform_pivot_x(l, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(l, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(l, LV_CLAMP(231, scale, 281), 0);
    return l;
}

// 笔刷笔画：x0, y0, x1, y1, 宽。坐标是笔画的两端（含圆头），画时两端各往里收半个笔宽
static const int16_t STROKES[][5] = {
    // K
    {78, 182, 66, 263, 32}, {82, 228, 137, 180, 26}, {86, 220, 140, 262, 26},
    // M
    {172, 184, 163, 274, 28}, {176, 190, 228, 262, 24}, {256, 186, 232, 258, 26}, {288, 184, 262, 266, 26},
    // /
    {344, 186, 304, 268, 20},
    // H
    {378, 194, 372, 276, 34}, {424, 182, 420, 276, 32}, {372, 238, 424, 236, 28},
};
#define N_STROKES (int)(sizeof STROKES / sizeof STROKES[0])

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);

    static lv_point_precise_t pt[N_STROKES][2];
    for (int i = 0; i < N_STROKES; i++) {
        float dx = STROKES[i][2] - STROKES[i][0], dy = STROKES[i][3] - STROKES[i][1];
        float k = STROKES[i][4] * 0.5f / sqrtf(dx * dx + dy * dy);
        pt[i][0] = (lv_point_precise_t){STROKES[i][0] + dx * k, STROKES[i][1] + dy * k};
        pt[i][1] = (lv_point_precise_t){STROKES[i][2] - dx * k, STROKES[i][3] - dy * k};
        lv_obj_t *l = lv_line_create(p);
        lv_obj_set_pos(l, 0, 0);
        lv_obj_set_size(l, UK_W, UK_W);
        lv_obj_set_style_line_width(l, STROKES[i][4], 0);
        lv_obj_set_style_line_color(l, lv_color_hex(C_BEIGE), 0);
        lv_obj_set_style_line_rounded(l, true, 0);
        lv_line_set_points(l, pt[i], 2);
    }

    // 车速右侧有一道深色投影，把白字和后面的笔刷隔开
    s_shadow = text_at(p, &font_jo5_173, C_BG, 248 + SHADOW, 173 + 2, "--");
    s_speed = text_at(p, &font_jo5_173, C_WHITE, 248, 173, "--");

    // P R N D：当前档位亮白，update 里设
    static const char *const G[] = {"P", "R", "N", "D"};
    for (int i = 0; i < 4; i++) s_gear[i] = scale_text(text_at(p, &font_cn_20, C_GEAR, 163 + 47 * i, 317, G[i]), 282);
}

static void update(const ride_state_t *s)
{
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
    uk_text(s_shadow, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
    char g = s->gear >= '1' && s->gear <= '9' ? 'D' : s->gear;
    for (int i = 0; i < 4; i++) uk_color(s_gear[i], g == "PRND"[i] ? C_WHITE : C_GEAR);
}

const dial_t dial_car_graffiti = {"graffiti", create, update, NULL, NULL, DIAL_MAIN};
