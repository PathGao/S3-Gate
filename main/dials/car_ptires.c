// 汽车 · P 档四轮胎压：黑底，上方时间，下面一条带小鼓包和粗段的白色横线，中间大号档位字母，
// 底部「左前 胎压 右前 / 左后 bar 右后」四轮胎压。
// 档位没有数据：字母固定画 P，不做高亮。胎压没有数据，四个位置都显示「--」。
#include "uk.h"
#include "app.h"
#include "sys.h"

#define C_BG    0x000000
#define C_TEXT  0xF4F4F8
#define C_LINE  0xEEF0F4

enum {
    LINE_X0 = 83, LINE_X1 = 384, LINE_Y = 119, LINE_W = 3,
    HUMP_X0 = 133, HUMP_X1 = 159, HUMP_H = 4,            // 鼓包：起止 x、高度
    BLK_X0 = 252, BLK_X1 = 322, BLK_TOP = 109, BLK_SLANT = 7,   // 粗段：顶边起止 x、顶边 y、两端斜边水平跨度
    NOTCH_N = 5, NOTCH_X0 = 264, NOTCH_STEP = 11,       // 粗段顶边的小暗口
    COL_L = 183, COL_R = 281, ROW1 = 348, ROW2 = 377,     // 胎压两列中心 x、两行中心 y
};

static lv_obj_t *s_time, *s_tire[4];

static void draw_face(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    float x0 = a.x1, y0 = a.y1;

    // 横线 + 鼓包：一条折线，圆头
    static const int16_t pts[][2] = {
        {LINE_X0, LINE_Y}, {HUMP_X0, LINE_Y}, {HUMP_X0 + 5, LINE_Y - HUMP_H}, {HUMP_X1 - 5, LINE_Y - HUMP_H},
        {HUMP_X1, LINE_Y}, {LINE_X1, LINE_Y},
    };
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.width = LINE_W;
    d.color = lv_color_hex(C_LINE);
    d.round_start = d.round_end = 1;
    for (unsigned i = 0; i + 1 < sizeof pts / sizeof pts[0]; i++) {
        d.p1 = (lv_point_precise_t){x0 + pts[i][0], y0 + pts[i][1]};
        d.p2 = (lv_point_precise_t){x0 + pts[i + 1][0], y0 + pts[i + 1][1]};
        lv_draw_line(layer, &d);
    }

    // 粗段：压在横线上的平行四边形，两端斜边「\」，中间矩形 + 两端三角，顶边几个小暗口
    int bot = LINE_Y + 2;
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = lv_color_hex(C_LINE);
    lv_area_t m = {a.x1 + BLK_X0 + BLK_SLANT, a.y1 + BLK_TOP, a.x1 + BLK_X1 - 1, a.y1 + bot};
    lv_draw_rect(layer, &r, &m);
    lv_draw_triangle_dsc_t t;
    lv_draw_triangle_dsc_init(&t);
    t.color = lv_color_hex(C_LINE);
    t.p[0] = (lv_point_precise_t){x0 + BLK_X0, y0 + BLK_TOP};
    t.p[1] = (lv_point_precise_t){x0 + BLK_X0 + BLK_SLANT, y0 + BLK_TOP};
    t.p[2] = (lv_point_precise_t){x0 + BLK_X0 + BLK_SLANT, y0 + bot + 1};
    lv_draw_triangle(layer, &t);
    t.p[0] = (lv_point_precise_t){x0 + BLK_X1, y0 + BLK_TOP};
    t.p[1] = (lv_point_precise_t){x0 + BLK_X1 + BLK_SLANT, y0 + bot + 1};
    t.p[2] = (lv_point_precise_t){x0 + BLK_X1, y0 + bot + 1};
    lv_draw_triangle(layer, &t);
    r.bg_color = lv_color_hex(C_BG);
    for (int i = 0; i < NOTCH_N; i++) {
        int nx = NOTCH_X0 + i * NOTCH_STEP;
        lv_area_t n = {a.x1 + nx, a.y1 + BLK_TOP, a.x1 + nx + 3, a.y1 + BLK_TOP + 1};
        lv_draw_rect(layer, &r, &n);
    }
}

static lv_obj_t *box(lv_obj_t *p, int x, int y, int w, int h, int r, uint32_t c)
{
    return uk_box(p, w, h, r, c, 0, LV_ALIGN_TOP_LEFT, x, y);
}

// 大写 P：竖笔 18 宽，碗右侧半圆，内孔 D 形
static void draw_p(lv_obj_t *p)
{
    box(p, 201, 176, 70, 72, 36, C_TEXT);    // 碗外框，右侧半圆
    box(p, 201, 176, 36, 72, 0, C_TEXT);     // 碗左半补直角
    box(p, 219, 190, 35, 41, 20, C_BG);      // 内孔，右侧半圆
    box(p, 219, 190, 15, 41, 0, C_BG);       // 内孔左侧直角
    box(p, 201, 176, 18, 113, 0, C_TEXT);    // 竖笔
}

static lv_obj_t *label_at(lv_obj_t *p, const lv_font_t *font, int x, int y, const char *text)
{
    lv_obj_t *l = uk_label(p, font, C_TEXT, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, text);
    return l;
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_CENTER, 0, 0);
    lv_obj_t *face = lv_obj_create(p);
    lv_obj_remove_style_all(face);
    lv_obj_set_size(face, UK_W, UK_W);
    lv_obj_set_pos(face, 0, 0);
    lv_obj_add_event_cb(face, draw_face, LV_EVENT_DRAW_MAIN, NULL);

    s_time = label_at(p, &font_cnb_32, 234, 79, "--:--");
    draw_p(p);

    // 四轮胎压：左前、右前、左后、右后
    static const int pos[4][2] = {{COL_L, ROW1}, {COL_R, ROW1}, {COL_L, ROW2}, {COL_R, ROW2}};
    for (int i = 0; i < 4; i++) s_tire[i] = label_at(p, &font_cnb_24, pos[i][0], pos[i][1], "--");
    lv_obj_t *cap = label_at(p, &font_cnb_24, 232, 353, "胎压");
    lv_obj_set_style_transform_pivot_x(cap, lv_pct(50), 0);   // 字高 24：24 号放大到 110%
    lv_obj_set_style_transform_pivot_y(cap, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(cap, 281, 0);
    lv_obj_t *bar = label_at(p, &font_cnb_16, 233, 378, "bar");
    lv_obj_set_style_transform_pivot_x(bar, lv_pct(50), 0);   // 字高 14：16 号放大到 110%
    lv_obj_set_style_transform_pivot_y(bar, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(bar, 281, 0);
}

static void update(const ride_state_t *s)
{
    (void)s;
    struct tm now;
    if (sys_clock(&now)) uk_text(s_time, "%02d:%02d", now.tm_hour, now.tm_min);
    else uk_text(s_time, "--:--");
    for (int i = 0; i < 4; i++) uk_text(s_tire[i], "--");   // 胎压没有数据
}

const dial_t dial_car_ptires = {"ptires", create, update, NULL, NULL, DIAL_MAIN};
