// 汽车 · 红日 / 月夜：车速写在大圆（白天红日、夜里月亮）里，下面数据卡写转速和水温，底部胶囊写状态和电压。
// 两套皮肤，点一下切换（右上「日/夜」）。山是矢量画的剪影（draw_mountain，不用图片），数据卡半透明，透出后面的山和天空。
// 白天、夜里用同一套版面。
#include <math.h>
#include "uk.h"
#include "app.h"
#include "s3ext.h"

typedef struct {
    uint32_t bg, bg_grad, band, edge_hi, edge_lo, tick, tick_red, star;
    uint32_t disc, speed, unit, line;
    uint32_t gear_fill, gear_border, gear_mark, hint, hint_dn;   // hint_dn：日/夜 暗的那一半（hint 40% 叠底色）
    uint32_t card, card_border, value, label, divider;
    uint32_t pill;
    uint32_t mt_top, mt_bottom, mt_cap, mt_line;   // 山：山体上下两端颜色、山顶积雪（夜里是金色）、轮廓线（0 = 不画）
    int disc_r, disc_y, line_w;
    bool stars;
} skin_t;

static const skin_t s_skins[2] = {
    {   // 白天：粉底红日
        .bg = 0xF9DDE0, .bg_grad = 0xF9DDE0, .band = 0xECC2DA, .edge_hi = 0xBFA9B3, .edge_lo = 0xE4B98A,
        .tick = 0xC09080, .tick_red = 0x8D2B4A, .star = 0xE0303A,
        .disc = 0xFE0108, .speed = 0xFFFFFF, .unit = 0xF7A3B6, .line = 0xC8917C,
        .gear_fill = 0xF7CDD5, .gear_border = 0x9E3A5A, .gear_mark = 0xC0203C, .hint = 0x9C7484, .hint_dn = 0xD7B4BF,
        .card = 0x232433, .card_border = 0x6E6A80, .value = 0xFFFFFF, .label = 0xF4B372, .divider = 0x5A5C70,
        .pill = 0x111B33, .mt_top = 0x3550C0, .mt_bottom = 0x14288F, .mt_cap = 0xF2EEF6, .mt_line = 0,
        .disc_r = 106, .disc_y = 169, .line_w = 3, .stars = false,
    },
    {   // 夜里：深蓝星空、月亮
        .bg = 0x16295A, .bg_grad = 0x04070D, .band = 0x565A72, .edge_hi = 0xD0D4E0, .edge_lo = 0xD0D4E0,
        .tick = 0xE6E6EE, .tick_red = 0xD86A8E, .star = 0xE6E6EE,
        .disc = 0xD8D8D8, .speed = 0x2A2830, .unit = 0x8C8C94, .line = 0xDADCE6,
        .gear_fill = 0x802550, .gear_border = 0xC84068, .gear_mark = 0xF6A1B6, .hint = 0xD9D8E1, .hint_dn = 0x606A86,
        .card = 0x0A0E14, .card_border = 0xB0AAA8, .value = 0xE2DFE3, .label = 0xE7E0D9, .divider = 0x6A6C78,
        .pill = 0x0A0E14, .mt_top = 0x07080D, .mt_bottom = 0x07080D, .mt_cap = 0xDCD9A6, .mt_line = 0xCBBF96,
        .disc_r = 86, .disc_y = 178, .line_w = 3, .stars = true,
    },
};

#define OK_DOT    0x20D040
#define OK_BATT   0x0AE317
#define OK_TXT    0xFFFFFF
#define BATT_IN   0x0B7A1C
#define BAD       0xD04A60
#define BAD_TXT   0xE4985D

enum { BAND_R = 214, BAND_W = 16, TICK_R = 184, CARD_X = 89, CARD_Y = 297, CARD_W = 284, CARD_H = 81,
       PILL_X = 124, PILL_Y = 403, PILL_W = 211, PILL_H = 40 };

// 夜空里转速刻度点以外的星星
static const struct { int16_t x, y, r; } s_star[] = {
    {314, 84, 2}, {156, 82, 1}, {79, 111, 3}, {121, 109, 2}, {84, 136, 3}, {104, 157, 4},
    {98, 176, 1}, {108, 182, 4}, {169, 268, 2}, {344, 278, 4}, {402, 295, 2},
};

static int s_skin;
static lv_obj_t *s_root, *s_speed, *s_rpm, *s_temp, *s_pill, *s_dot, *s_state, *s_batt, *s_volt;
static lv_obj_t *s_gear, *s_gear_bar;   // 档位字、没有档位时的横杠
static DIAL_BSS ride_state_t s_last;

static lv_obj_t *label_at(lv_obj_t *p, const lv_font_t *font, uint32_t color,
                          int x, int y, const char *text)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(label, text);
    return label;
}

// 字不许非等比缩放，等比只许 90%–110%
static void scale_label(lv_obj_t *label, int scale)
{
    lv_obj_set_style_transform_pivot_x(label, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(label, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(label, LV_CLAMP(231, scale, 281), 0);
}

static lv_obj_t *rect(lv_obj_t *p, int x, int y, int w, int h, int radius, uint32_t c)
{
    return uk_box(p, w, h, radius, c, 0, LV_ALIGN_TOP_LEFT, x, y);
}

static void arc_seg(lv_obj_t *p, int r, int w, int start, int sweep, uint32_t c)
{
    lv_obj_t *a = uk_arc(p, r, w, start, sweep, c, c);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_MAIN);
}

static void dot_at(lv_obj_t *p, int x, int y, int r, uint32_t c)
{
    uk_dot(p, r, c, LV_ALIGN_TOP_LEFT, x - r, y - r);
}


// ---- 山（剪影，白天、夜里同一个形状）----
// 山坡：每个高度 y 上山离中线的半宽，越往下越缓（富士山那样上陡下缓）。山顶是 y=264 的一段平台
static const struct { int16_t y, dx; } MT[] = {
    {264, 22}, {270, 32}, {283, 46}, {298, 60}, {320, 86}, {345, 115}, {365, 140}, {378, 165}, {388, 200}, {400, 235}, {466, 300},
};
#define MT_N (int)(sizeof MT / sizeof MT[0])
#define SNOW_Y 298   // 积雪下沿的齿根

static float mt_dx(float y)
{
    if (y <= MT[0].y) return MT[0].dx;
    for (int i = 0; i < MT_N - 1; i++)
        if (y <= MT[i + 1].y)
            return MT[i].dx + (MT[i + 1].dx - MT[i].dx) * (y - MT[i].y) / (MT[i + 1].y - MT[i].y);
    return MT[MT_N - 1].dx;
}

// 一行：中间实心，两端各一个按覆盖率半透明的像素，坡边不出锯齿
static void mt_row(lv_layer_t *layer, int ox, int oy, int y, float dx, lv_color_t c)
{
    float xl = UK_C - dx, xr = UK_C + dx;
    int il = (int)ceilf(xl), ir = (int)floorf(xr) - 1;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = c;
    lv_area_t a = {ox + il, oy + y, ox + ir, oy + y};
    if (ir >= il) lv_draw_rect(layer, &d, &a);
    d.bg_opa = (lv_opa_t)((il - xl) * 255);
    a.x1 = a.x2 = ox + il - 1;
    if (d.bg_opa > 8) lv_draw_rect(layer, &d, &a);
    a.x1 = a.x2 = ox + ir + 1;
    if (d.bg_opa > 8) lv_draw_rect(layer, &d, &a);
}

static void tri(lv_layer_t *layer, int ox, int oy, float x0, float y0, float x1, float y1, float x2, float y2, lv_color_t c)
{
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.p[0] = (lv_point_precise_t){ox + x0, oy + y0};
    d.p[1] = (lv_point_precise_t){ox + x1, oy + y1};
    d.p[2] = (lv_point_precise_t){ox + x2, oy + y2};
    d.color = c;
    lv_draw_triangle(layer, &d);
}

static void draw_mountain(lv_event_t *e)
{
    const skin_t *k = &s_skins[s_skin];
    lv_area_t b;
    lv_obj_get_coords(lv_event_get_target(e), &b);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_color_t top = lv_color_hex(k->mt_top), bot = lv_color_hex(k->mt_bottom), cap = lv_color_hex(k->mt_cap);
    // 山体：从上到下渐变；积雪那几行先整行涂雪，再用山体色的齿把下沿啃成锯齿
    for (int y = MT[0].y; y < UK_W; y++) {
        lv_color_t c = y < SNOW_Y ? cap : lv_color_mix(bot, top, (y - SNOW_Y) * 255 / (UK_W - SNOW_Y));
        mt_row(layer, b.x1, b.y1, y, mt_dx(y + 0.5f), c);
    }
    // 齿：最外两颗贴着山坡，中间六颗，齿尖高低错开。齿底多压 2 px 进山体，接缝看不见
    float xl = UK_C - mt_dx(SNOW_Y), xr = UK_C + mt_dx(SNOW_Y);
    static const int16_t peak[6] = {286, 280, 288, 288, 280, 286};
    const float x0 = 185, x6 = 281, step = (x6 - x0) / 6;
    tri(layer, b.x1, b.y1, xl, SNOW_Y + 2, x0, SNOW_Y + 2, UK_C - mt_dx(283), 283, top);
    tri(layer, b.x1, b.y1, xl, SNOW_Y + 2, x0, SNOW_Y + 2, x0, SNOW_Y - 1, top);
    tri(layer, b.x1, b.y1, xr, SNOW_Y + 2, x6, SNOW_Y + 2, UK_C + mt_dx(283), 283, top);
    tri(layer, b.x1, b.y1, xr, SNOW_Y + 2, x6, SNOW_Y + 2, x6, SNOW_Y - 1, top);
    for (int i = 0; i < 6; i++) {
        float a = x0 + step * i;
        tri(layer, b.x1, b.y1, a, SNOW_Y + 2, a + step, SNOW_Y + 2, a + step / 2, peak[i], top);
    }
    if (!k->mt_line) return;
    // 夜里：山体和夜空几乎一样黑，沿两侧山坡描一道细金线
    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    l.color = lv_color_hex(k->mt_line);
    l.width = 2;
    l.round_start = l.round_end = 1;
    for (int side = -1; side <= 1; side += 2)
        for (int i = 2; i < MT_N - 1; i++) {
            l.p1 = (lv_point_precise_t){b.x1 + UK_C + side * MT[i].dx, b.y1 + MT[i].y};
            l.p2 = (lv_point_precise_t){b.x1 + UK_C + side * MT[i + 1].dx, b.y1 + MT[i + 1].y};
            lv_draw_line(layer, &l);
        }
}

// 日/夜：当前那一半亮，另一半暗显（字色 40% 叠底色）；不知道日夜时两半都暗。
// 日夜由设置键 nig 和手机 #n 合成（s3ext_night，和框架切日夜皮肤同一个来源）。只是显示，不是按钮
static lv_obj_t *s_dn;
static uint32_t s_dn_on, s_dn_off;

static void daynight_create(lv_obj_t *l, uint32_t on, uint32_t off)
{
    s_dn = l;
    s_dn_on = on;
    s_dn_off = off;
    lv_label_set_recolor(l, true);
    uk_color(l, off);   // 「/」和不亮的那一半用底色
}

static void daynight_set(const ride_state_t *s)
{
    if (!s_dn) return;
    int n = s3ext_night(s->night_cfg, s->night_known, s->night_phone);
    uk_text(s_dn, "#%06X 日#/#%06X 夜#", (unsigned)(n == 0 ? s_dn_on : s_dn_off), (unsigned)(n == 1 ? s_dn_on : s_dn_off));
}

static void build(lv_obj_t *p)
{
    const skin_t *k = &s_skins[s_skin];
    s_root = p;
    lv_obj_t *bg = uk_box(p, UK_W, UK_W, 0, k->bg, 0, LV_ALIGN_CENTER, 0, 0);
    if (k->bg_grad != k->bg) {
        lv_obj_set_style_bg_grad_color(bg, lv_color_hex(k->bg_grad), 0);
        lv_obj_set_style_bg_grad_dir(bg, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_main_stop(bg, 60, 0);
        lv_obj_set_style_bg_grad_stop(bg, 200, 0);
    }

    // 外圈宽带（下方让给山），右侧两段细弧是装饰（挨着「日/夜」）
    arc_seg(p, BAND_R, BAND_W, 135, 270, k->band);
    arc_seg(p, 226, 2, 322, 17, k->edge_hi);
    arc_seg(p, 226, 2, 22, 14, k->edge_lo);

    // 转速刻度点：174° 起每 31.7° 一个，最后一个红；332° 那个让给「日/夜」
    for (int i = 0; i < 7; i++) {
        if (i == 5) continue;
        float a = (174.4f + 31.67f * i) * 3.14159265f / 180.0f;
        dot_at(p, UK_C + (int)lroundf(TICK_R * cosf(a)), UK_C + (int)lroundf(TICK_R * sinf(a)),
               s_skin ? 3 : 2, i == 6 ? k->tick_red : k->tick);
    }
    if (k->stars)
        for (size_t i = 0; i < sizeof s_star / sizeof s_star[0]; i++)
            dot_at(p, s_star[i].x, s_star[i].y, s_star[i].r, k->star);

    rect(p, 72, 243, 76, k->line_w, 0, k->line);
    rect(p, 327, 236, 63, k->line_w, 0, k->line);

    lv_obj_t *disc = uk_dot(p, k->disc_r, k->disc, LV_ALIGN_TOP_LEFT, UK_C - k->disc_r, k->disc_y - k->disc_r);
    if (s_skin) {
        lv_obj_set_style_shadow_width(disc, 50, 0);
        lv_obj_set_style_shadow_spread(disc, 8, 0);
        lv_obj_set_style_shadow_color(disc, lv_color_hex(k->disc), 0);
        lv_obj_set_style_shadow_opa(disc, LV_OPA_50, 0);
    } else {
        dot_at(p, 172, 150, 2, k->star);
        dot_at(p, 289, 214, 2, k->star);
    }

    // 山在太阳 / 月亮前面、车速后面
    lv_obj_t *mt = lv_obj_create(p);
    lv_obj_remove_style_all(mt);
    lv_obj_remove_flag(mt, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(mt, UK_W, UK_W);
    lv_obj_add_event_cb(mt, draw_mountain, LV_EVENT_DRAW_MAIN, NULL);

    // 「0」字高取 69：等比 97%
    s_speed = label_at(p, &font_mxb_96, k->speed, 233, 178, "--");
    scale_label(s_speed, 248);
    lv_obj_t *unit = label_at(p, &font_cnb_11, k->unit, 236, 232, "KM/H");
    lv_obj_set_style_text_letter_space(unit, 7, 0);

    // 档位框：ride_state.gear（OBD PID A4，手动挡 1–9）有数时框里写档位，没有时画一道横杠
    lv_obj_t *gear = uk_box(p, 42, 52, 5, k->gear_fill, 0, LV_ALIGN_TOP_LEFT, 343, 167);
    lv_obj_set_style_border_color(gear, lv_color_hex(k->gear_border), 0);
    lv_obj_set_style_border_width(gear, 2, 0);
    s_gear_bar = rect(p, 350, 191, 28, 4, 1, k->gear_mark);
    s_gear = label_at(p, &font_mxb_40, k->gear_mark, 364, 193, "");
    daynight_create(label_at(p, &font_cnb_10, k->hint, 387, 149, "日/夜"), k->hint, k->hint_dn);
    // 右下不画「表/设」切换格（没有这个功能）

    lv_obj_t *card = uk_box(p, CARD_W, CARD_H, 9, k->card, 0, LV_ALIGN_TOP_LEFT, CARD_X, CARD_Y);
    lv_obj_set_style_border_color(card, lv_color_hex(k->card_border), 0);
    lv_obj_set_style_border_width(card, s_skin ? 2 : 1, 0);
    lv_obj_set_style_bg_opa(card, 160, 0);   // 半透明，透出后面的山和天空
    rect(p, 232, 307, 2, 58, 0, k->divider);
    s_rpm = label_at(p, &font_mxb_40, k->value, 160, 328, "--");
    s_temp = label_at(p, &font_mxb_40, k->value, 305, 327, "--");
    label_at(p, &font_cnb_16, k->label, 160, 361, "RPM");
    label_at(p, &font_cnb_14, k->label, 303, 360, "水温");

    s_pill = uk_box(p, PILL_W, PILL_H, LV_RADIUS_CIRCLE, k->pill, 0, LV_ALIGN_TOP_LEFT, PILL_X, PILL_Y);
    s_dot = uk_dot(p, 4, OK_DOT, LV_ALIGN_TOP_LEFT, 133, 419);
    s_state = label_at(p, &font_cnb_16, OK_TXT, 181, 423, "实时");
    rect(p, 223, 415, 1, 16, 0, 0x3A4058);
    // 汽车蓄电池（公共画法），电量按电瓶电压，没充满的部分画暗绿底
    s_batt = uk_batt(p, UK_BATT_LINE | UK_BATT_POSTS, 19, 15, OK_BATT, BATT_IN);
    lv_obj_align(s_batt, LV_ALIGN_TOP_LEFT, 231, 415);
    s_volt = label_at(p, &font_mxb_20, OK_TXT, 279, 424, "--");
}

static void update(const ride_state_t *s)
{
    daynight_set(s);
    s_last = *s;
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    uk_show(s_gear, s->gear != 0);
    uk_show(s_gear_bar, s->gear == 0);
    // OBD 各项按自己的 has_ 标志显示：车不支持的那项「--」
    bool obd = s->obd_connected, has_bv = obd && s->has_batt_v;
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
    if (obd && s->has_rpm) uk_text(s_rpm, "%d", s->rpm);
    else uk_text(s_rpm, "--");
    if (obd && s->has_coolant) uk_text(s_temp, "%d°", s->coolant_c);
    else uk_text(s_temp, "--");
    if (has_bv) uk_text(s_volt, "%.1fV", s->batt_v);
    else uk_text(s_volt, "--");
    // 电压低于 12 V 或高于 15 V：胶囊变红框、橙字，写「电压异常」
    bool bad = has_bv && (s->batt_v < 12.0f || s->batt_v > 15.0f);
    lv_obj_set_style_border_width(s_pill, bad ? 2 : 0, 0);
    lv_obj_set_style_border_color(s_pill, lv_color_hex(BAD), 0);
    uk_bg(s_dot, bad ? BAD_TXT : OK_DOT);
    uk_text(s_state, bad ? "电压异常" : obd ? "实时" : "未连接");
    uk_color(s_state, bad ? BAD_TXT : OK_TXT);
    uk_show(s_dot, obd);
    uk_color(s_volt, bad ? BAD_TXT : OK_TXT);
    uk_batt_color(s_batt, bad ? BAD : OK_BATT, bad ? 0x3A0A14 : BATT_IN);
    uk_batt_set(s_batt, uk_batt_pct_12v(has_bv, s->batt_v));
}

static void create(lv_obj_t *p)
{
    build(p);
}

static void tap(int x, int y)
{
    (void)x;
    (void)y;
    s_skin ^= 1;
    lv_obj_t *p = s_root;
    lv_obj_clean(p);
    build(p);
    update(&s_last);
}

const dial_t dial_car_sunmoon = {"sunmoon", create, update, NULL, tap, DIAL_MAIN, &s_skin, 2};
