// 汽车 · 车内温度罗盘：黑底，一圈 12 根方位刻度（北方那根换成红三角），W/S/E 字母和红色 N，
// 中间大字车内温度和「车内温度」。
// 车内温度：板上 IMU 片上温度减偏移的估算值（has_cabin），没有时数字显示「--」，°C 位置照留。
// 航向：手机导航发来位置（pos_ok）时刻度圈按航向转；没有时固定在默认角度（REF_HDG）。
#include <math.h>
#include "uk.h"
#include "app.h"

#define C_BG     0x000000
#define C_TEXT   0xF0DCF4     // 大字温度、°C
#define C_LABEL  0xDCCCE4     // 「车内温度」、方位字母
#define C_TICK   0xD0C8DC
#define C_RED    0xE8293F     // N 和指北三角

enum {
    REF_HDG = 258,            // 默认：W 在上偏右 11°，N 在右偏下 12°
    TICK_R0 = 178, TICK_R1 = 193, TICK_W = 4,
    TRI_TIP = 191, TRI_BASE = 165, TRI_HALF = 10,
    LETTER_R = 150,
    NUM_RIGHT = 239, NUM_Y = 234,                 // 温度数字右边缘、数字竖直中心
    DEG_X = 263, DEG_Y = 219, DEG_R = 12, DEG_W = 5,   // ° 小圆圈：圆心、外半径、线宽
    C_X = 303, C_Y = 236, C_RX = 19, C_RY = 27, C_W = 6, C_GAP = 30,   // C：椭圆中心、半轴、线宽、开口半角
};

static lv_obj_t *s_face, *s_num, *s_letter[4];
static int s_hdg = -1;

static float rad(float deg) { return deg * 3.14159265f / 180.0f; }

static void draw_face(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    float cx = a.x1 + UK_C, cy = a.y1 + UK_C;
    int north = 270 - s_hdg;   // 北在屏幕上的角度（LVGL 约定）

    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.width = TICK_W;
    d.color = lv_color_hex(C_TICK);
    d.round_start = d.round_end = 1;
    for (int i = 1; i < 12; i++) {
        float t = rad(north + i * 30);
        d.p1 = (lv_point_precise_t){cx + TICK_R0 * cosf(t), cy + TICK_R0 * sinf(t)};
        d.p2 = (lv_point_precise_t){cx + TICK_R1 * cosf(t), cy + TICK_R1 * sinf(t)};
        lv_draw_line(layer, &d);
    }

    // 指北红三角，尖朝外
    float t = rad(north + 2.5f), ux = cosf(t), uy = sinf(t);
    lv_draw_triangle_dsc_t tr;
    lv_draw_triangle_dsc_init(&tr);
    tr.color = lv_color_hex(C_RED);
    tr.p[0] = (lv_point_precise_t){cx + TRI_TIP * ux, cy + TRI_TIP * uy};
    tr.p[1] = (lv_point_precise_t){cx + TRI_BASE * ux - TRI_HALF * uy, cy + TRI_BASE * uy + TRI_HALF * ux};
    tr.p[2] = (lv_point_precise_t){cx + TRI_BASE * ux + TRI_HALF * uy, cy + TRI_BASE * uy - TRI_HALF * ux};
    lv_draw_triangle(layer, &tr);

    // °：小圆圈
    lv_draw_arc_dsc_t ad;
    lv_draw_arc_dsc_init(&ad);
    ad.color = lv_color_hex(C_TEXT);
    ad.center = (lv_point_t){a.x1 + DEG_X, a.y1 + DEG_Y};
    ad.radius = DEG_R;
    ad.width = DEG_W;
    ad.start_angle = 0;
    ad.end_angle = 360;
    lv_draw_arc(layer, &ad);

    // C：竖长椭圆弧，右侧开口，两端平头
    d.color = lv_color_hex(C_TEXT);
    d.width = C_W;
    d.round_start = d.round_end = 0;
    for (int deg = C_GAP; deg < 360 - C_GAP; deg += 4) {
        int nx = deg + 4 > 360 - C_GAP ? 360 - C_GAP : deg + 4;
        d.round_start = deg != C_GAP;
        d.round_end = nx != 360 - C_GAP;
        d.p1 = (lv_point_precise_t){a.x1 + C_X + C_RX * cosf(rad(deg)), a.y1 + C_Y + C_RY * sinf(rad(deg))};
        d.p2 = (lv_point_precise_t){a.x1 + C_X + C_RX * cosf(rad(nx)), a.y1 + C_Y + C_RY * sinf(rad(nx))};
        lv_draw_line(layer, &d);
    }
}

static lv_obj_t *label_at(lv_obj_t *p, const lv_font_t *font, uint32_t color, int x, int y, const char *text)
{
    lv_obj_t *l = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, text);
    return l;
}

// 等比缩放，只许 90%–110%
static void scale_label(lv_obj_t *l, int scale, int pivot_x)
{
    lv_obj_set_style_transform_pivot_x(l, pivot_x, 0);
    lv_obj_set_style_transform_pivot_y(l, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(l, LV_CLAMP(231, scale, 281), 0);
}

static void place_letters(void)
{
    static const int off[4] = {0, 90, 180, 270};   // N E S W 相对北的角度
    int north = 270 - s_hdg;
    for (int i = 0; i < 4; i++) {
        float t = rad(north + off[i]);
        lv_obj_align(s_letter[i], LV_ALIGN_CENTER, (int)lroundf(LETTER_R * cosf(t)), (int)lroundf(LETTER_R * sinf(t)));
    }
    lv_obj_invalidate(s_face);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_CENTER, 0, 0);
    s_face = lv_obj_create(p);
    lv_obj_remove_style_all(s_face);
    lv_obj_set_size(s_face, UK_W, UK_W);
    lv_obj_set_pos(s_face, 0, 0);
    lv_obj_add_event_cb(s_face, draw_face, LV_EVENT_DRAW_MAIN, NULL);

    static const char *const name[4] = {"N", "E", "S", "W"};
    for (int i = 0; i < 4; i++) {
        s_letter[i] = label_at(p, &font_cnb_24, i == 0 ? C_RED : C_LABEL, UK_C, UK_C, name[i]);
        scale_label(s_letter[i], 281, lv_pct(50));
    }

    // 温度数字右对齐到 NUM_RIGHT，°C 位置固定
    s_num = uk_label(p, &font_lato_88, C_TEXT, LV_ALIGN_RIGHT_MID, NUM_RIGHT - UK_W, NUM_Y - UK_C);
    scale_label(s_num, 231, lv_pct(100));

    lv_obj_t *cap = label_at(p, &font_cnb_32, C_LABEL, 233, 301, "车内温度");
    lv_obj_set_style_text_letter_space(cap, 6, 0);
    scale_label(cap, 231, lv_pct(50));

    s_hdg = REF_HDG;
    place_letters();
}

static void update(const ride_state_t *s)
{
    int hdg = (s->phone_connected && s->pos_ok) ? (s->pos_hdg % 360 + 360) % 360 : REF_HDG;
    if (hdg != s_hdg) {
        s_hdg = hdg;
        place_letters();
    }
    int cabin = 0;
    bool cabin_ok = ride_cabin_c(s, &cabin);   // 设置键 ctmp = 1 时是 OBD 车外温度
    uk_text(s_num, cabin_ok ? "%d" : "--", cabin);
}

const dial_t dial_car_cabin = {"cabin", create, update, NULL, NULL, DIAL_MAIN};
