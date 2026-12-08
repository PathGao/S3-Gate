// 汽车 · 大字车速警告盘：顶部时间，下面一条带小凸起和五道斜纹的横线，
// 四角四个红色椭圆点（车门），中间车门提示、大字车速、km/h，右侧橙色引线和倒车档箭头，底部四轮胎压。
// 车门、胎压没有数据：车门提示和胎压显示「--」，档位箭头里显示档位（没有数据「--」），四个车门点画成暗灰（不报假警）。
#include <math.h>
#include "uk.h"
#include "app.h"
#include "sys.h"
static lv_obj_t *s_gear;

#define C_WHITE  0xFFFFFF
#define C_TIME   0xF1F1F3
#define C_GREY   0x6A6E75
#define C_BAR    0xEAEFF1
#define C_LINE   0xA8A8AA
#define C_STRIPE 0xEAEAEA
#define C_BUMP   0xD2D2D4     // 凸起顶上比横线亮（凸起那段更白更粗）
#define C_ORANGE 0xE39536
#define C_DOOR   0x3A3A3E     // 车门没有数据：红点（0xDC2436）改暗灰
#define C_BLACK  0x000000

enum {
    LINE_Y = 99,               // 横线所在行（1 px 灰线）
    BUMP_X0 = 105, BUMP_X1 = 113, BUMP_X2 = 131, BUMP_X3 = 139, BUMP_Y = 96,
    STRIPE_X = 259, STRIPE_TOP = 88, STRIPE_BOT = LINE_Y, STRIPE_W = 13, STRIPE_STEP = 18, STRIPE_SLANT = 10,
    // 斜纹底边直接落到横线上（和线连上），比原来窄 2 px、高 2 px
    DOOR_A = 13, DOOR_B = 16,  // 椭圆半轴（短、长），长轴沿圆周切线
    SPEED_X = 235, SPEED_Y = 242, SPEED_RIGHT = 342,         // 车速字框右沿最远到这里（箭头左沿 350）
};

static lv_obj_t *s_time, *s_speed;

static lv_obj_t *label_at(lv_obj_t *p, const lv_font_t *font, uint32_t color, int x, int y, const char *text)
{
    lv_obj_t *l = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, text);
    return l;
}

static void tri(lv_layer_t *layer, uint32_t c, float x0, float y0, float x1, float y1, float x2, float y2)
{
    lv_draw_triangle_dsc_t t;
    lv_draw_triangle_dsc_init(&t);
    t.color = lv_color_hex(c);
    t.p[0] = (lv_point_precise_t){x0, y0};
    t.p[1] = (lv_point_precise_t){x1, y1};
    t.p[2] = (lv_point_precise_t){x2, y2};
    lv_draw_triangle(layer, &t);
}

static void line(lv_layer_t *layer, uint32_t c, int w, float x0, float y0, float x1, float y1)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = lv_color_hex(c);
    d.width = w;
    d.round_start = d.round_end = 1;
    d.p1 = (lv_point_precise_t){x0, y0};
    d.p2 = (lv_point_precise_t){x1, y1};
    lv_draw_line(layer, &d);
}

static void circle(lv_layer_t *layer, uint32_t c, float x, float y, int r, int w)
{
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.color = lv_color_hex(c);
    d.center = (lv_point_t){(int)lroundf(x), (int)lroundf(y)};
    d.radius = r;
    d.width = w;
    d.start_angle = 0;
    d.end_angle = 360;
    lv_draw_arc(layer, &d);
}

// 斜放的椭圆点：用圆头粗线画成胶囊（宽 2a，长 2b），rot 是短轴方向
static void ellipse(lv_layer_t *layer, uint32_t c, float x, float y, float a, float b, float rot)
{
    float ux = -sinf(rot) * (b - a), uy = cosf(rot) * (b - a);
    line(layer, c, (int)(2 * a), x - ux, y - uy, x + ux, y + uy);
}

static void fill_row(lv_layer_t *layer, uint32_t c, int x0, int x1, int y)
{
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = lv_color_hex(c);
    lv_area_t a = {x0, y, x1, y};
    lv_draw_rect(layer, &r, &a);
}

static void draw_static(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    float ox = a.x1, oy = a.y1;

    // 横线和左侧的小凸起
    line(layer, C_LINE, 1, ox, oy + LINE_Y, ox + BUMP_X0, oy + LINE_Y);
    line(layer, C_LINE, 1, ox + BUMP_X3, oy + LINE_Y, ox + UK_W, oy + LINE_Y);
    // 凸起：两肩按余弦缓起缓落（圆肩，不是折角），2 px 粗、比横线亮
    float px = BUMP_X0, py = LINE_Y;
    for (int k = 1; k <= 16; k++) {
        float x, y;
        if (k <= 6) {
            float t = k / 6.0f;
            x = BUMP_X0 + (BUMP_X1 - BUMP_X0) * t;
            y = LINE_Y - (LINE_Y - BUMP_Y) * (1 - cosf(t * 3.14159265f)) / 2;
        } else if (k <= 10) {
            x = BUMP_X1 + (BUMP_X2 - BUMP_X1) * (k - 6) / 4.0f;
            y = BUMP_Y;
        } else {
            float t = (k - 10) / 6.0f;
            x = BUMP_X2 + (BUMP_X3 - BUMP_X2) * t;
            y = BUMP_Y + (LINE_Y - BUMP_Y) * (1 - cosf(t * 3.14159265f)) / 2;
        }
        line(layer, C_BUMP, 2, ox + px, oy + py, ox + x, oy + y);
        px = x, py = y;
    }

    // 五道斜纹（上沿偏左），逐行填，免得两个三角拼出接缝
    for (int i = 0; i < 5; i++)
        for (int y = STRIPE_TOP; y < STRIPE_BOT; y++) {
            int x = STRIPE_X + i * STRIPE_STEP + (y - STRIPE_TOP) * STRIPE_SLANT / (STRIPE_BOT - STRIPE_TOP - 1);
            fill_row(layer, C_STRIPE, ox + x, ox + x + STRIPE_W - 1, oy + y);
        }

    // 四个车门点：长轴沿圆周切线
    static const int door[4][2] = {{37, 129}, {429, 129}, {37, 337}, {429, 337}};
    for (int i = 0; i < 4; i++) {
        float rot = atan2f(door[i][1] - UK_C, door[i][0] - UK_C);   // 半径方向 = 短轴方向
        ellipse(layer, C_DOOR, ox + door[i][0], oy + door[i][1], DOOR_A, DOOR_B, rot);
    }

    // 橙色引线：小圆环 + 实心点，斜线下来再横着走，末端一个点
    circle(layer, C_ORANGE, ox + 326.5f, oy + 153.5f, 10, 2);
    circle(layer, C_ORANGE, ox + 326.5f, oy + 153.5f, 5, 5);
    line(layer, C_ORANGE, 2, ox + 331, oy + 162, ox + 349.5f, oy + 191.5f);
    line(layer, C_ORANGE, 2, ox + 349.5f, oy + 191.5f, ox + 418, oy + 191.5f);
    circle(layer, C_ORANGE, ox + 418, oy + 191.5f, 3, 3);

    // 档位箭头：方杆 + 三角头，下面一道 V 形细线
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = lv_color_hex(C_ORANGE);
    lv_area_t shaft = {ox + 370, oy + 211, ox + 396, oy + 247};
    lv_draw_rect(layer, &r, &shaft);
    tri(layer, C_ORANGE, ox + 350, oy + 246, ox + 417, oy + 246, ox + 383.5f, oy + 279.5f);
    line(layer, C_ORANGE, 2, ox + 349.5f, oy + 251, ox + 383.5f, oy + 285);
    line(layer, C_ORANGE, 2, ox + 383.5f, oy + 285, ox + 417.5f, oy + 251);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BLACK, 0, LV_ALIGN_CENTER, 0, 0);
    lv_obj_t *art = lv_obj_create(p);
    lv_obj_remove_style_all(art);
    lv_obj_set_size(art, UK_W, UK_W);
    lv_obj_set_pos(art, 0, 0);
    lv_obj_add_event_cb(art, draw_static, LV_EVENT_DRAW_MAIN, NULL);

    // 时间：思源黑体 Normal 40，数字高 29
    s_time = label_at(p, &font_shs_40, C_TIME, 233, 48, "--:--");
    label_at(p, &font_cn_32, C_WHITE, 233, 127, "--");          // 车门提示：没有数据
    // 车速：思源黑体加粗 188，「1」高 144
    s_speed = label_at(p, &font_heimd_188, C_WHITE, SPEED_X, SPEED_Y, "--");
    label_at(p, &font_cn_24, C_GREY, 233, 342, "km/h");
    s_gear = label_at(p, &font_mb_20, C_BLACK, 383, 245, "--");   // 档位

    // 胎压四格：没有数据
    label_at(p, &font_cn_32, C_WHITE, 171, 392, "--");
    label_at(p, &font_cn_32, C_WHITE, 295, 392, "--");
    label_at(p, &font_cn_32, C_WHITE, 171, 428, "--");
    label_at(p, &font_cn_32, C_WHITE, 295, 428, "--");
    label_at(p, &font_cn_32, C_WHITE, 233, 399, "胎压");
    label_at(p, &font_cn_24, C_BAR, 234, 433, "bar");
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    struct tm t;
    if (sys_clock(&t)) uk_text(s_time, "%02d:%02d", t.tm_hour, t.tm_min);
    else uk_text(s_time, "--:--");

    int v = uk_speed(s);
    if (uk_speed_ok(s)) uk_text(s_speed, "%d", v);
    else uk_text(s_speed, "--");
    // 三位数时右对齐到箭头左边，不和档位箭头、引线重叠
    lv_obj_update_layout(s_speed);
    int w = lv_obj_get_width(s_speed);
    int x = SPEED_X;
    if (x + w / 2 > SPEED_RIGHT) x = SPEED_RIGHT - w / 2;
    lv_obj_align(s_speed, LV_ALIGN_CENTER, x - UK_C, SPEED_Y - UK_C);
}

const dial_t dial_car_warn = {"warn", create, update, NULL, NULL, DIAL_MAIN};
