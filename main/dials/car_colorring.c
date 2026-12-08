// 汽车 · 极简彩环车速：一圈细橙环，上排电量图标和油量百分比，中间大字车速，下面 KM/H 和档位位。
#include "uk.h"
#include "app.h"
static lv_obj_t *s_gear;

#define C_BG     0x121020
#define C_RING   0xF6B47F
#define C_GLOW   0x2E1008
#define C_EDGE   0xB4641E
#define C_WHITE  0xF6E2F6
#define C_GREY   0x9A8EA0
#define C_UNIT   0x675D6E
#define C_CELL_OFF 0x342E3E   // 暗格

static lv_obj_t *s_speed, *s_pct;

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *font, uint32_t color, int x, int y, const char *text)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(label, text);
    return label;
}

static void scale_text(lv_obj_t *label, int scale)
{
    lv_obj_set_style_transform_pivot_x(label, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(label, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(label, LV_CLAMP(231, scale, 281), 0);
}

// 油量/电量格：十根右倾斜条，每根 10%。例如 43% = 四根满条 + 第五根从底往上亮三成（像个小脚）。
// 只画有电的部分：满条整根亮，正在减少的那根从底往上按剩余比例亮，没电的不画。没数据十根全暗。
enum { BAR_W = 6, BAR_GAP = 3, SLANT = 8, CELLS = 10, ICON_H = 30,
       ICON_W = CELLS * (BAR_W + BAR_GAP) - BAR_GAP + SLANT };

static lv_obj_t *s_icon;
static int s_fuel = -2;   // -1：没有油量数据；-2：还没刷新过

// 第 i 格（共 n 格）亮多少：0 全暗，1 满格，中间是正在减少的那一格。pct < 0 表示没有数据。
static float cell_fill(int pct, int i, int n)
{
    if (pct < 0) return 0;
    float f = pct * n / 100.0f - i;
    return f < 0 ? 0 : f > 1 ? 1 : f;
}

static void quad(lv_layer_t *layer, uint32_t color, lv_point_precise_t a, lv_point_precise_t b,
                 lv_point_precise_t c, lv_point_precise_t d)
{
    lv_draw_triangle_dsc_t t;
    lv_draw_triangle_dsc_init(&t);
    t.color = lv_color_hex(color);
    t.p[0] = a, t.p[1] = b, t.p[2] = c;
    lv_draw_triangle(layer, &t);
    t.p[0] = a, t.p[1] = c, t.p[2] = d;
    lv_draw_triangle(layer, &t);
    // 再按另一条对角线各画一遍：两半的抗锯齿接缝会在斜条中间留一道暗线，这样盖住
    t.p[0] = a, t.p[1] = b, t.p[2] = d;
    lv_draw_triangle(layer, &t);
    t.p[0] = b, t.p[1] = c, t.p[2] = d;
    lv_draw_triangle(layer, &t);
}

// 斜条从底边往上 f（0..1）那一段
static void slant_bar(lv_layer_t *layer, uint32_t color, float x, float bot, float f)
{
    float h = ICON_H * f, dx = SLANT * f;
    quad(layer, color, (lv_point_precise_t){x, bot}, (lv_point_precise_t){x + dx, bot - h},
         (lv_point_precise_t){x + dx + BAR_W, bot - h}, (lv_point_precise_t){x + BAR_W, bot});
}

static void draw_icon(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(obj, &a);
    float x0 = a.x1, bot = a.y1 + ICON_H;
    for (int i = 0; i < CELLS; i++) {
        float x = x0 + i * (BAR_W + BAR_GAP);
        if (s_fuel < 0) slant_bar(layer, C_CELL_OFF, x, bot, 1);
        else {
            float f = cell_fill(s_fuel, i, CELLS);
            if (f > 0) slant_bar(layer, C_GREY, x, bot, f);
        }
    }
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_CENTER, 0, 0);
    // 环两侧各有一圈约 4 px 的暗橙光晕。
    uk_arc(p, 218, 20, 0, 360, C_GLOW, C_GLOW);
    uk_arc(p, 216, 16, 0, 360, C_EDGE, C_EDGE);   // 环芯两侧 2 px 饱和橙过渡
    uk_arc(p, 214, 12, 0, 360, C_RING, C_RING);

    s_icon = lv_obj_create(p);
    lv_obj_remove_style_all(s_icon);
    lv_obj_set_size(s_icon, ICON_W, ICON_H);
    lv_obj_set_pos(s_icon, 143, 93 - ICON_H / 2);   // 左缘不变
    lv_obj_add_event_cb(s_icon, draw_icon, LV_EVENT_DRAW_MAIN, NULL);
    s_pct = text_at(p, &font_cnb_32, C_GREY, 288, 96, "--%");
    scale_text(s_pct, 281);

    uk_box(p, 45, 10, 5, C_WHITE, 0, LV_ALIGN_CENTER, 254 - UK_C, 133 - UK_C);

    // 方角宽体：S3GateWide 180 号，不缩放。
    s_speed = text_at(p, &font_sw_180, C_WHITE, 233, 230, "--");
    lv_obj_t *unit = text_at(p, &font_cnb_24, C_UNIT, 233, 324, "KM/H");   // 粗笔画，用 Noto Sans SC Bold
    lv_obj_set_style_text_letter_space(unit, 3, 0);
    s_gear = text_at(p, &font_mb_56, C_WHITE, 230, 391, "--");   // 档位
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
    int fuel = s->obd_connected && s->has_fuel ? LV_CLAMP(0, s->fuel_pct, 100) : -1;
    if (fuel >= 0) uk_text(s_pct, "%d%%", fuel);
    else uk_text(s_pct, "--%%");
    if (fuel != s_fuel) {
        s_fuel = fuel;
        lv_obj_invalidate(s_icon);
    }
}

const dial_t dial_car_colorring = {"colorring", create, update, NULL, NULL, DIAL_MAIN};
