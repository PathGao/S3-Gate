// 汽车 · 赛博彩色碎片：中间粗体大档位，四周散落静态彩色碎片；上排斜纹电量格、续航、圆环图标，下排车内温度。
// 档位、续航没有数据时显示「--」。车内温度是估算值（has_cabin）。电量格按 fuel_pct 亮格。
// 碎片画成静态（不加定时器和动画）。
#include <math.h>
#include "uk.h"
#include "app.h"
static lv_obj_t *s_gear, *s_range;

#define BG      0x0C121C
#define GEAR    0xBCAEE4
#define TEXT    0xA8A6BC
#define TEXT2   0xA0A4B2
#define ICON    0x8C8EA0
#define CELL_ON 0xA49CC4
#define CELL_OFF 0x2C2C3E

enum { CELLS = 12, CELL_X = 111, CELL_STEP = 6, CELL_Y0 = 109, CELL_Y1 = 79, CELL_SLANT = 9 };

typedef struct { short x, y, deg, len, w; uint32_t c; } bit_t;
// 碎片：中心、长边角度（0 = 水平，顺时针为正）、长、宽、颜色
static const bit_t BITS[] = {
    {189, 32, 85, 16, 6, 0xE0185A}, {321, 47, 88, 17, 9, 0x22DA35}, {168, 66, 0, 14, 6, 0xE8804A},
    {375, 101, -49, 20, 8, 0xD8E040}, {391, 131, 13, 16, 11, 0xD010C0}, {246, 132, -37, 15, 7, 0xB020B0},
    {290, 136, 2, 11, 5, 0x3A3AB0}, {298, 150, -68, 8, 3, 0xA04070}, {358, 201, -19, 11, 7, 0xC02E90},
    {126, 207, 85, 18, 9, 0xD8E040}, {408, 208, -22, 22, 10, 0x4A18E0}, {299, 244, -25, 14, 8, 0xD8E060},
    {142, 276, 85, 8, 5, 0x3020A0}, {290, 276, 1, 11, 5, 0x5048B0}, {159, 298, -50, 12, 9, 0x30E040},
    {139, 322, 62, 18, 9, 0x30E040}, {385, 324, 38, 12, 7, 0x3830B0}, {348, 372, 8, 10, 8, 0xD01850},
    {108, 373, -48, 20, 11, 0xE0103C}, {151, 391, -54, 12, 10, 0x30B0D0}, {224, 419, -60, 9, 7, 0x30C8A0},
    {64, 288, 0, 8, 4, 0x3030A0}, {377, 241, 90, 10, 4, 0xA0D080}, {120, 345, -40, 10, 5, 0xD89080},
    {177, 358, 0, 9, 3, 0xE0E0E0}, {77, 96, -60, 8, 3, 0x803050},
    {184, 212, -71, 20, 9, 0x4A20E0},   // 压在档位字左上角
};
#define NBITS (int)(sizeof BITS / sizeof BITS[0])

static lv_point_precise_t s_bit_pts[NBITS][2];
static lv_point_precise_t s_cell_pts[CELLS][2];
static lv_obj_t *s_cell[CELLS], *s_cabin;

static lv_obj_t *line(lv_obj_t *p, lv_point_precise_t *pts, int w, uint32_t c)
{
    lv_obj_t *l = lv_line_create(p);
    lv_obj_set_pos(l, 0, 0);
    lv_obj_set_size(l, UK_W, UK_W);
    lv_line_set_points(l, pts, 2);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(c), 0);
    return l;
}

static lv_obj_t *text(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_TOP_LEFT, x, y);
    lv_label_set_text(l, t);
    return l;
}

static void ring(lv_obj_t *p, int cx, int cy, int r, int w, uint32_t c)
{
    lv_obj_t *o = uk_box(p, 2 * r, 2 * r, LV_RADIUS_CIRCLE, BG, 0, LV_ALIGN_TOP_LEFT, cx - r, cy - r);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(o, w, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(c), 0);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);

    // 上排：斜纹电量格（12 根斜条，按油量/电量亮）、续航、圆环图标
    for (int i = 0; i < CELLS; i++) {
        int x = CELL_X + CELL_STEP * i;
        s_cell_pts[i][0] = (lv_point_precise_t){x, CELL_Y0};
        s_cell_pts[i][1] = (lv_point_precise_t){x + CELL_SLANT, CELL_Y1};
        s_cell[i] = line(p, s_cell_pts[i], 3, CELL_OFF);
    }
    s_range = text(p, &font_rjb_36, TEXT, 200, 76, "--km");
    ring(p, 322, 91, 15, 3, ICON);
    ring(p, 322, 91, 9, 3, ICON);

    // 档位
    s_gear = uk_label(p, &font_mb_128, GEAR, LV_ALIGN_CENTER, -3, -10);
    lv_label_set_text(s_gear, "--");

    // 下排：车内温度
    // 字高约 25、中等粗细：思源黑体粗 24 等比放大 110%（字高 22 → 24），以左边为轴
    lv_obj_t *cabin = text(p, &font_cnb_24, TEXT2, 176, 375, "车内");
    lv_obj_set_style_transform_pivot_x(cabin, 0, 0);
    lv_obj_set_style_transform_pivot_y(cabin, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(cabin, 281, 0);
    s_cabin = text(p, &font_rjb_36, TEXT2, 239, 375, "--");
    text(p, &font_rjb_36, TEXT2, 274, 375, "°C");

    // 碎片：静态
    for (int i = 0; i < NBITS; i++) {
        const bit_t *b = &BITS[i];
        float a = b->deg * 3.14159265f / 180.0f, dx = cosf(a) * b->len / 2, dy = sinf(a) * b->len / 2;
        s_bit_pts[i][0] = (lv_point_precise_t){b->x - dx, b->y - dy};
        s_bit_pts[i][1] = (lv_point_precise_t){b->x + dx, b->y + dy};
        line(p, s_bit_pts[i], b->w, b->c);
    }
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
    bool cabin_ok = ride_cabin_c(s, &cabin);   // 设置键 ctmp = 1 时是 OBD 车外温度
    uk_text(s_cabin, cabin_ok ? "%d" : "--", cabin);
    int lit = s->has_fuel ? (LV_CLAMP(0, s->fuel_pct, 100) * CELLS + 50) / 100 : 0;
    for (int i = 0; i < CELLS; i++)
        lv_obj_set_style_line_color(s_cell[i], lv_color_hex(i < lit ? CELL_ON : CELL_OFF), 0);
}

const dial_t dial_car_confetti = {"confetti", create, update, NULL, NULL, DIAL_MAIN};
