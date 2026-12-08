// 汽车 · 填色扫过弧：车速刻度从 0 扫到指针处填色，内圈蓝弧，底部油量弧。
// 两套配色，点一下屏幕切换：0 = 橙蓝（红外环、0–160），1 = 蓝环黄（青外环、0–240）。
#include <math.h>
#include "uk.h"
#include "app.h"

#ifndef CAR_FILL_PAL
#define CAR_FILL_PAL 0
#endif


typedef struct {
    int max, label_step, minor_step, major_step;
    uint32_t ring, ring_in;          // 外环、外环内侧暗线（0 = 没有）
    uint32_t blue;
    uint32_t fill0, fill1;           // 扫过弧：0 处颜色、指针处颜色
    uint32_t lit_tick;               // 扫过区的刻度
    uint32_t needle_in, needle_out;  // 指针根部、尖端
    int needle_w;
    uint32_t label, label_lit, tick_minor, tick_major, scale_line;
    uint32_t fuel, fuel_off, info, unit;
    bool range;                      // true：中间显示续航框；false：显示油量百分比
    int start, sweep;                // 0 的角度、0 到满量程扫过的角度
    int blue_w, fuel_w;
    uint32_t bg;
    int blue_r, label_dr;            // 蓝弧外半径；刻度数字外沿所贴的圆外移多少
    float needle_r[4];               // 指针三段的分界半径（根部到尖端）
} pal_t;

static const pal_t PAL[2] = {
    {160, 20, 4, 20, 0x930A36, 0, 0x135CF0, 0xB18822, 0xC57219, 0xE8B848, 0xF59C10, 0xE8500E, 12,
     0xE8C8DE, 0xF0C070, 0x9A90A6, 0xE8D0E5, 0, 0x3FDC8E, 0x6A6070, 0x3FD98A, 0xB898B0, true, 162, 217, 12, 22, 0x222130,
     98, 0, {96, 140, 160, 175}},
    {240, 40, 10, 20, 0x18DFF6, 0x0A3B5E, 0x1460E8, 0xE0A818, 0xF0A020, 0xD0A020, 0xF08020, 0xE8401A, 8,
     0xC4BCEC, 0xF4F0EC, 0xD8D4F0, 0xF4F2FF, 0x6E6890, 0x2CC4A6, 0x6A6488, 0x30D8A8, 0xA8A0D8, false, 167, 222, 9, 14, 0x201F26,
     96, 8, {86, 140, 160, 172}},
};

enum {
    TICK_R = 177, BLOCK_R = 156, LABEL_OUT = 139,
    FILL_R = 173, FILL_W = 7, FILL_N = 12,
    FUEL_R = 178, FUEL_A = 44, FUEL_SWEEP = 88,
};

static int s_pal = CAR_FILL_PAL;
static lv_obj_t *s_root, *s_speed, *s_info, *s_fill[FILL_N], *s_dyn[2], *s_erase, *s_needle[3], *s_fuel_on, *s_fuel_off;
static lv_obj_t *s_label[16];
static lv_obj_t *s_rng_icon, *s_rng_dot, *s_rng_km;   // 续航框：图标外框、里面的小方块、km
static int s_nlabel, s_lit_n = -1;
static DIAL_BSS lv_point_precise_t s_pts[3][2];
static DIAL_BSS ride_state_t s_last;

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, t);
    return l;
}

// 续航框「图标 数字 km」按数字宽度整体居中在 x = 231，数字位数变了也不压 km
static void range_place(void)
{
    lv_point_t n, k;
    lv_text_get_size(&n, lv_label_get_text(s_info), &font_bc_40, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_text_get_size(&k, "km", &font_rcb_21, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int kw = k.x * 282 / 256, w = 18 + 5 + n.x + 3 + kw, left = 231 - w / 2;
    lv_obj_align(s_rng_icon, LV_ALIGN_TOP_LEFT, left, 324);
    lv_obj_align(s_rng_dot, LV_ALIGN_TOP_LEFT, left + 5, 330);
    lv_obj_align(s_info, LV_ALIGN_CENTER, left + 23 + n.x / 2 - UK_C, 337 - UK_C);
    lv_obj_align(s_rng_km, LV_ALIGN_CENTER, left + 23 + n.x + 3 + kw / 2 - UK_C, 339 - UK_C);
}

// 等比缩放只许 90%–110%
static void scale_text(lv_obj_t *l, int scale)
{
    lv_obj_set_style_transform_pivot_x(l, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(l, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(l, LV_CLAMP(231, scale, 281), 0);
}

static lv_obj_t *band(lv_obj_t *p, int r, int w, int start, int sweep, uint32_t c)
{
    lv_obj_t *a = uk_arc(p, r, w, start, sweep, c, c);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_INDICATOR);
    return a;
}

static lv_obj_t *line(lv_obj_t *p, int w, uint32_t c)
{
    lv_obj_t *l = lv_line_create(p);
    lv_obj_set_pos(l, 0, 0);
    lv_obj_set_size(l, UK_W, UK_W);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(c), 0);
    return l;
}

static void radial(lv_obj_t *l, lv_point_precise_t *pt, float deg, float r0, float r1)
{
    float a = deg * 3.14159265f / 180.0f, c = cosf(a), s = sinf(a);
    pt[0] = (lv_point_precise_t){UK_C + r0 * c, UK_C + r0 * s};
    pt[1] = (lv_point_precise_t){UK_C + r1 * c, UK_C + r1 * s};
    lv_line_set_points(l, pt, 2);
}

// 从 0 起的 n 格扫过刻度（每格 step km/h）：n = 0 只有 0 处一根，n < 0 不画
static lv_obj_t *lit_ticks(const pal_t *P, int r, int n, int step, int len, int w)
{
    if (n < 0) return NULL;
    return uk_ticks(s_root, r, P->start, (int)lroundf((float)P->sweep * n * step / P->max), LV_MAX(n, 1),
                    0, len, len, w, w, P->lit_tick, P->lit_tick, -1, 0);
}

static uint32_t mix(uint32_t a, uint32_t b, int k, int n)
{
    uint32_t r = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        int ca = (a >> sh) & 0xFF, cb = (b >> sh) & 0xFF;
        r |= (uint32_t)(ca + (cb - ca) * k / n) << sh;
    }
    return r;
}

static float speed_deg(const pal_t *P, float v)
{
    return P->start + P->sweep * LV_CLAMP(0.0f, v, (float)P->max) / P->max;
}

static void build(lv_obj_t *p)
{
    const pal_t *P = &PAL[s_pal];
    s_root = p;
    s_dyn[0] = s_dyn[1] = s_erase = NULL;
    s_lit_n = -1;
    uk_box(p, UK_W, UK_W, 0, P->bg, 0, LV_ALIGN_TOP_LEFT, 0, 0);

    // 外环
    if (P->ring_in) {
        band(p, 232, 8, 0, 360, P->ring);
        band(p, 224, 6, 0, 360, P->ring_in);
    } else {
        band(p, 225, 10, 0, 360, P->ring);
    }

    // 刻度：细线 + 外圈细弧（配色 1）
    if (P->scale_line) band(p, 179, 2, P->start, P->sweep, P->scale_line);
    int n_minor = P->max / P->minor_step, n_major = P->max / P->major_step;
    if (s_pal == 0) {
        // 没扫过的样子：灰细刻度，整格是白线加白块。扫过的部分先用底色盖掉，再在 update 里画黄刻度
        uk_ticks(p, TICK_R, P->start, P->sweep, n_minor, 0, 12, 12, 2, 2, P->tick_minor, P->tick_minor, -1, 0);
        uk_ticks(p, TICK_R, P->start, P->sweep, n_major, 1, 24, 24, 3, 3, P->tick_major, P->tick_major, -1, 0);
        uk_ticks(p, BLOCK_R, P->start, P->sweep, n_major, 1, 11, 11, 9, 9, P->tick_major, P->tick_major, -1, 0);
        s_erase = band(p, TICK_R + 1, TICK_R + 2 - BLOCK_R + 11, P->start, 1, P->bg);
        uk_show(s_erase, false);
    } else {
        uk_ticks(p, 160, P->start, P->sweep, n_minor, 0, 3, 3, 3, 3, P->tick_minor, P->tick_minor, -1, 0);
        uk_ticks(p, 163, P->start, P->sweep, n_major, 1, 14, 14, 5, 5, P->tick_major, P->tick_major, -1, 0);
    }

    // 扫过弧（配色 0 是实心渐变带，配色 1 由密刻度组成）
    for (int i = 0; i < FILL_N; i++) {
        s_fill[i] = band(p, FILL_R, FILL_W, P->start, 1, mix(P->fill0, P->fill1, i, FILL_N - 1));
        uk_show(s_fill[i], false);
    }

    // 刻度数字。配色 0 照 04 逐个量：数字比刻度块早约 1°，中心半径 120–132，贴近刻度块但不压
    static const float pal0_a[] = {161.0f, 188.3f, 215.6f, 242.9f, 270.2f, 297.5f, 322.0f, 352.1f, 379.4f};
    static const uint8_t pal0_r[] = {132, 127, 125, 126, 127, 129, 121, 120, 120};
    s_nlabel = P->max / P->label_step + 1;
    for (int i = 0; i < s_nlabel; i++) {
        float a = (s_pal == 0 ? pal0_a[i] : P->start + (float)P->sweep * i / (s_nlabel - 1)) * 3.14159265f / 180.0f;
        char t[8];
        snprintf(t, sizeof t, "%d", i * P->label_step);
        // 配色 1：数字的外沿贴着同一个圆（宽的数字中心更靠里）
        lv_point_t sz;
        lv_text_get_size(&sz, t, &font_rcb_30, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        float r = LABEL_OUT + P->label_dr - (sz.x * 0.5f * fabsf(cosf(a)) + 11.5f * fabsf(sinf(a)));
        if (s_pal == 0) r = pal0_r[i];
        s_label[i] = text_at(p, &font_rcb_30, P->label, UK_C + (int)lroundf(r * cosf(a)),
                             UK_C + (int)lroundf(r * sinf(a)), t);
        scale_text(s_label[i], 282);
    }

    // 内圈蓝弧
    band(p, P->blue_r, P->blue_w, 155, 229, P->blue);

    // 指针：根部到尖端三段渐变
    for (int i = 0; i < 3; i++) s_needle[i] = line(p, P->needle_w, mix(P->needle_in, P->needle_out, i, 2));

    // 车速和单位
    // 配色 0 是窄粗体（Roboto Condensed Bold 放大 110%），配色 1 是宽一些的粗体
    if (s_pal == 0) {
        s_speed = text_at(p, &font_rcb_80, 0xFFFFFF, 232, 230, "--");
        scale_text(s_speed, 282);
    } else {
        s_speed = text_at(p, &font_sbd_84, 0xFFFFFF, 232, 230, "--");
    }
    scale_text(text_at(p, &font_rcb_21, P->unit, 232, 282, "km/h"), 282);

    // 中间信息：续航框或油量百分比
    if (P->range) {
        s_rng_icon = uk_box(p, 18, 26, 3, P->bg, P->info, LV_ALIGN_TOP_LEFT, 183, 324);
        lv_obj_set_style_border_width(s_rng_icon, 3, 0);
        s_rng_dot = uk_box(p, 8, 8, 1, P->info, 0, LV_ALIGN_TOP_LEFT, 188, 330);
        s_info = text_at(p, &font_bc_40, P->info, 228, 337, "--");
        s_rng_km = text_at(p, &font_rcb_21, P->info, 266, 339, "km");
        scale_text(s_rng_km, 282);
        range_place();
    } else {
        s_info = text_at(p, &font_rcb_20, P->info, 220, 340, "--");
        scale_text(s_info, 282);
    }

    // 油量弧：E 在 136°（左下）到 F 在 44°（右下），绿色从 E 往 F 填
    s_fuel_off = band(p, FUEL_R - 4, 12, FUEL_A, FUEL_SWEEP, P->fuel_off);
    s_fuel_on = band(p, FUEL_R, P->fuel_w, FUEL_A, FUEL_SWEEP, P->fuel);
    band(p, FUEL_R, P->fuel_w, FUEL_A + FUEL_SWEEP, 4, 0xD8204A);
    static lv_point_precise_t ft[3][2];
    for (int i = 0; i < 3; i++)
        radial(line(p, 3, 0xF0F0F0), ft[i], FUEL_A + FUEL_SWEEP * (3 - i) / 4.0f, FUEL_R - P->fuel_w - 3, FUEL_R + 2);
    text_at(p, &font_cnb_16, 0xF0F0F0, 132, 332, "E");
    text_at(p, &font_cnb_16, 0xF0F0F0, 334, 330, "F");
    scale_text(text_at(p, &font_rcb_21, P->unit, 232, 370, "1/2"), 282);
}

static void update(const ride_state_t *s)
{
    const pal_t *P = &PAL[s_pal];
    s_last = *s;
    bool ok = uk_speed_ok(s);
    int v = ok ? uk_speed(s) : 0;
    uk_text(s_speed, ok ? "%d" : "--", v);

    // 扫过弧和指针
    float end = speed_deg(P, v), span = end - P->start;
    for (int i = 0; i < FILL_N; i++) {
        uk_show(s_fill[i], s_pal == 0 && span > 0.5f);
        if (s_pal != 0 || span <= 0.5f) continue;
        int a0 = P->start + (int)lroundf(span * i / FILL_N), a1 = P->start + (int)lroundf(span * (i + 1) / FILL_N);
        lv_arc_set_rotation(s_fill[i], a0);
        lv_arc_set_bg_angles(s_fill[i], 0, LV_MAX(a1 - a0, 1));
    }
    int step = s_pal == 0 ? P->minor_step : 1;
    int lit = v / step;
    if (s_erase) {
        uk_show(s_erase, span > 0.5f);
        lv_arc_set_rotation(s_erase, P->start - 1);
        lv_arc_set_bg_angles(s_erase, 0, (int)lroundf(span) + 1);
    }
    if (lit != s_lit_n) {
        s_lit_n = lit;
        for (int i = 0; i < 2; i++) {
            if (s_dyn[i]) lv_obj_delete(s_dyn[i]);
            s_dyn[i] = NULL;
        }
        if (s_pal == 0) {
            // 扫过：细黄刻度在填色带内侧，整格变成粗黄块
            s_dyn[0] = lit_ticks(P, 164, v > 0 ? lit : -1, P->minor_step, 12, 2);
            s_dyn[1] = lit_ticks(P, BLOCK_R, v > 0 ? v / P->major_step : -1, P->major_step, 11, 9);
        } else {
            // 扫过的部分由每 1 km/h 一根的黄色密刻度组成
            s_dyn[0] = lit_ticks(P, 178, v > 0 ? lit : -1, 1, 17, 2);
        }
        for (int i = 0; i < 2; i++)
            if (s_dyn[i]) lv_obj_move_to_index(s_dyn[i], lv_obj_get_index(s_label[0]));
    }
    for (int i = 0; i < s_nlabel; i++)
        uk_color(s_label[i], ok && i * P->label_step <= v ? P->label_lit : P->label);
    for (int i = 0; i < 3; i++) radial(s_needle[i], s_pts[i], end, P->needle_r[i], P->needle_r[i + 1]);

    // 油量
    int fuel = s->obd_connected && s->has_fuel ? LV_CLAMP(0, s->fuel_pct, 100) : 0;
    int on = FUEL_SWEEP * fuel / 100;
    uk_show(s_fuel_on, on > 0);
    if (on > 0) {
        lv_arc_set_rotation(s_fuel_on, FUEL_A + FUEL_SWEEP - on);
        lv_arc_set_bg_angles(s_fuel_on, 0, on);
    }
    if (!P->range) {
        if (s->obd_connected && s->has_fuel) uk_text(s_info, "%d%%", fuel);
        else uk_text(s_info, "--");
    } else {
        // 续航 km，没有数据「--」
        if (s->range_km >= 0) uk_text(s_info, "%d", s->range_km);
        else uk_text(s_info, "--");
        range_place();
    }
}

static void create(lv_obj_t *p)
{
    build(p);
}

static void tap(int x, int y)
{
    (void)x;
    (void)y;
    s_pal ^= 1;
    lv_obj_t *p = s_root;
    lv_obj_clean(p);
    build(p);
    update(&s_last);
}

const dial_t dial_car_fill = {"fill", create, update, NULL, tap, DIAL_MAIN, &s_pal, 2};
