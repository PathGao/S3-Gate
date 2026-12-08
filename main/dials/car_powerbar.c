// 汽车 · 功率条胎压四角：顶部时间，下面左右两段功率条（左能量回收、右输出）和读数，中央大号车速，
// 档位和四角胎压，底部油量/电量百分比和续航。外圈一条 300° 的弧随车速填色，紫到粉的渐变按角度固定。
// 没有的数据（功率、档位、胎压、续航）显示「--」，位置照留；功率条没有数据时不填。
// 功率读 ride_state.has_ev_kw / ev_kw（电机功率，负数 = 回收；要车厂私有 PID，标准 OBD 没有）：
// 回收时左段从中间往左亮绿、左读数「-N kW」，输出时右段从中间往右亮、右读数「N kW」，另一边写 0。
#include <math.h>
#include <time.h>
#include "uk.h"
#include "app.h"
#include "sys.h"
static lv_obj_t *s_gear, *s_range;

#define C_BG     0x0B0F12
#define C_TRACK  0x2C363C
#define C_BAR    0x303539
#define C_GREEN  0x84E03C
#define C_TIME   0xEEA872
#define C_WHITE  0xF2F2F6
#define C_SPEED  0xF0E6F8
#define C_UNIT   0xA8ACB8
#define C_PCT    0xA6E08C
#define C_RANGE  0x6A80E6
#define C_PCTU   0xA6AAB0
#define C_KMU    0xBCC2BA

enum {
    ARC_R = 199, ARC_W = 11, ARC_START = 120, ARC_SWEEP = 300,
    SPEED_MAX = 200,
};

// 渐变色标（角度固定，填到哪就显示到哪）
static const struct { int deg; uint32_t c; } s_grad[] = {
    {120, 0x821EB2}, {145, 0x9D29B9}, {165, 0xC93AB8}, {175, 0xDA4AB8}, {185, 0xE9419C},
    {195, 0xD54783}, {205, 0xCF4670}, {300, 0xE84858}, {420, 0xF06040},
};

static lv_obj_t *s_arc, *s_time, *s_speed, *s_pct;
static lv_obj_t *s_regen, *s_out, *s_regen_bar, *s_out_bar;   // 功率读数、功率条亮段
enum { REGEN_X0 = 114, REGEN_X1 = 226, OUT_X0 = 247, OUT_X1 = 356, REGEN_MAX_KW = 40, OUT_MAX_KW = 150 };
static int s_fill_deg = -1;   // 填到的角度跨度，-1 = 还没设

static uint32_t grad_at(int deg)
{
    int n = sizeof s_grad / sizeof s_grad[0];
    if (deg <= s_grad[0].deg) return s_grad[0].c;
    for (int i = 1; i < n; i++) {
        if (deg <= s_grad[i].deg) {
            int t = (deg - s_grad[i - 1].deg) * 255 / (s_grad[i].deg - s_grad[i - 1].deg);
            return lv_color_to_u32(lv_color_mix(lv_color_hex(s_grad[i].c), lv_color_hex(s_grad[i - 1].c), t)) & 0xFFFFFF;
        }
    }
    return s_grad[n - 1].c;
}

static void arc_seg(lv_layer_t *layer, int cx, int cy, int a0, int a1, uint32_t c, bool round)
{
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = cx;
    d.center.y = cy;
    d.radius = ARC_R;
    d.width = ARC_W;
    d.start_angle = a0;
    d.end_angle = a1;
    d.color = lv_color_hex(c);
    d.rounded = round;
    lv_draw_arc(layer, &d);
}

static void arc_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    int cx = (a.x1 + a.x2 + 1) / 2, cy = (a.y1 + a.y2 + 1) / 2;
    int fill = LV_MAX(s_fill_deg, 0);
    arc_seg(layer, cx, cy, ARC_START + fill, ARC_START + ARC_SWEEP, C_TRACK, true);
    // 渐变：每 1° 一小段，每段画 3° 盖住上一段的末端抗锯齿，免得出现细缝。起点是圆头
    for (int d = 0; d < fill; d++)
        arc_seg(layer, cx, cy, ARC_START + d, ARC_START + LV_MIN(d + 3, fill), grad_at(ARC_START + d), d == 0);
}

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

// 只许等比缩放 90%–110%；pivot 放在对齐的那一边
static void scale_text(lv_obj_t *label, int scale, int pivot_pct)
{
    lv_obj_set_style_transform_pivot_x(label, lv_pct(pivot_pct), 0);
    lv_obj_set_style_transform_pivot_y(label, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(label, LV_CLAMP(231, scale, 281), 0);
}

static lv_obj_t *bar(lv_obj_t *p, int x0, int x1, int y, uint32_t c)
{
    return uk_box(p, x1 - x0, 11, 6, c, 0, LV_ALIGN_TOP_LEFT, x0, y - 5);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_CENTER, 0, 0);

    s_arc = lv_obj_create(p);
    lv_obj_remove_style_all(s_arc);
    lv_obj_remove_flag(s_arc, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_arc, 2 * ARC_R + 2, 2 * ARC_R + 2);
    lv_obj_align(s_arc, LV_ALIGN_CENTER, 2, 4);   // 弧心在 (235,237)
    lv_obj_add_event_cb(s_arc, arc_draw, LV_EVENT_DRAW_MAIN, NULL);

    s_time = text_at(p, &font_cn_32, C_TIME, 237, 85, "--:--");

    // 功率条：左段回收、右段输出，没有数据不填
    bar(p, REGEN_X0, REGEN_X1, 127, C_BAR);
    bar(p, OUT_X0, OUT_X1, 128, C_BAR);
    s_regen_bar = bar(p, REGEN_X1 - 11, REGEN_X1, 127, C_GREEN);
    s_out_bar = bar(p, OUT_X0, OUT_X0 + 11, 128, C_GREEN);
    s_regen = text_edge(p, &font_cn_24, C_WHITE, 119, 153, false, 90, "-- kW");
    scale_text(s_regen, 266, 0);
    s_out = text_edge(p, &font_cn_24, C_WHITE, 347, 155, true, 90, "-- kW");
    scale_text(s_out, 266, 100);

    s_speed = text_at(p, &font_num_150, C_SPEED, 233, 225, "--");
    scale_text(s_speed, 232, 50);
    scale_text(text_at(p, &font_cn_14, C_UNIT, 227, 295, "km/h"), 281, 50);

    // 档位和四角胎压
    s_gear = text_at(p, &font_mb_56, C_SPEED, 233, 346, "--");
    scale_text(s_gear, 281, 50);
    scale_text(text_edge(p, &font_cn_24, C_WHITE, 182, 330, true, 60, "--"), 281, 100);
    scale_text(text_edge(p, &font_cn_24, C_WHITE, 182, 363, true, 60, "--"), 281, 100);
    scale_text(text_edge(p, &font_cn_24, C_WHITE, 281, 332, false, 60, "--"), 281, 0);
    scale_text(text_edge(p, &font_cn_24, C_WHITE, 281, 364, false, 60, "--"), 281, 0);

    // 底部：油量/电量 %、续航 km
    s_pct = text_edge(p, &font_cn_24, C_PCT, 194, 407, true, 60, "--");
    scale_text(s_pct, 281, 100);
    scale_text(text_edge(p, &font_cn_24, C_PCTU, 201, 407, false, 30, "%"), 266, 0);
    s_range = text_edge(p, &font_cn_24, C_RANGE, 274, 408, true, 60, "--");
    scale_text(s_range, 281, 100);
    scale_text(text_edge(p, &font_cn_24, C_KMU, 281, 409, false, 40, "km"), 266, 0);
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    // 续航 km，没有数据「--」
    if (s->range_km >= 0) uk_text(s_range, "%d", s->range_km);
    else uk_text(s_range, "--");
    struct tm now;
    if (sys_clock(&now)) uk_text(s_time, "%02d:%02d", now.tm_hour, now.tm_min);
    else uk_text(s_time, "--:--");

    bool ok = uk_speed_ok(s);
    int v = ok ? LV_CLAMP(0, uk_speed(s), 999) : 0;
    uk_text(s_speed, ok ? "%d" : "--", v);
    int fill = LV_MIN(v, SPEED_MAX) * ARC_SWEEP / SPEED_MAX;
    if (fill != s_fill_deg) {
        s_fill_deg = fill;
        lv_obj_invalidate(s_arc);
    }

    if (s->has_fuel) uk_text(s_pct, "%d", LV_CLAMP(0, s->fuel_pct, 100));
    else uk_text(s_pct, "--");

    // 功率：没有数据两边「-- kW」、条不填
    bool kw_ok = s->obd_connected && s->has_ev_kw;
    int kw = kw_ok ? (int)lroundf(s->ev_kw) : 0;
    int regen = kw < 0 ? -kw : 0, out = kw > 0 ? kw : 0;
    if (kw_ok) {
        if (regen) uk_text(s_regen, "-%d kW", regen);
        else uk_text(s_regen, "0 kW");
        uk_text(s_out, "%d kW", out);
    } else {
        uk_text(s_regen, "-- kW");
        uk_text(s_out, "-- kW");
    }
    int rw = LV_MIN(regen, REGEN_MAX_KW) * (REGEN_X1 - REGEN_X0) / REGEN_MAX_KW;
    int ow = LV_MIN(out, OUT_MAX_KW) * (OUT_X1 - OUT_X0) / OUT_MAX_KW;
    uk_show(s_regen_bar, rw > 0);
    uk_show(s_out_bar, ow > 0);
    if (rw > 0) {   // 两头圆，最短一个圆
        rw = LV_MAX(rw, 11);
        lv_obj_set_width(s_regen_bar, rw);
        lv_obj_set_x(s_regen_bar, REGEN_X1 - rw);
    }
    if (ow > 0) lv_obj_set_width(s_out_bar, LV_MAX(ow, 11));
}

const dial_t dial_car_powerbar = {"powerbar", create, update, NULL, NULL, DIAL_MAIN};
