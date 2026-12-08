// 汽车 · 分段粗环：一圈 0–8 千转的粗彩环（每格 36°，0 在正下方），颜色按区段固定；短指针从中心盘伸进彩环指转速。
// 中间时间、车速、km/h、档位；8 千转之后一段描边空扇区里放驾驶模式标签（没有数据，显示 --）。
// 两套配色，点一下屏幕切换：0 = 彩色分段（白/黄/橙），1 = 粉白带橙红（中间是车速或功率，见下）。
// 预览默认画第 0 套；第 1 套用 -DCAR_BURST_PAL=1 编译出图。
#include <math.h>
#include <string.h>
#include <time.h>
#include "uk.h"
#include "app.h"
#include "sys.h"
static lv_obj_t *s_gear;

#ifndef CAR_BURST_PAL
#define CAR_BURST_PAL 0
#endif

#define PI_F 3.14159265f

enum {
    MAX_RPM = 8000,
    RING_R = 217, RING_W = 61,        // 彩环外半径、宽（内沿 156）
    LABEL_R = 188,
    NEEDLE_N = 6,                     // 指针颜色的色标个数
    NEEDLE_R0 = 89, NEEDLE_R1 = 178,  // 指针里端、外端半径
};

typedef struct {
    uint32_t bg;
    uint32_t zone[3];                 // 0–4、4–6、6–8 千转三段颜色（0 往回到空扇区那段同 zone[0]）
    uint32_t mark;                    // 刻度数字和刻度线
    uint32_t ghost_line, ghost_fill;  // 8 千转之后的描边空扇区
    uint32_t tag;                     // 驾驶模式标签底色
    uint32_t time, speed, unit, gear, bracket;
    const lv_font_t *time_font, *speed_font, *unit_font;
    int time_scale, speed_scale, unit_scale;
    int time_y, speed_y, unit_y, gear_y;
    bool brackets;                    // 档位四角括线（41 有，38 没有）
    uint32_t rule;                    // 单位两边的灰短线
    int rule_y;
    uint32_t needle[6];               // 指针从里端到外端的六个色标，中间连续插值
} pal_t;

static const pal_t PAL[2] = {
    {   // 0：彩色分段（41）
        .bg = 0x0A0507, .zone = {0xFFFFFF, 0xF9FF16, 0xF27B28}, .mark = 0x3A1A10,
        .ghost_line = 0x6A6072, .ghost_fill = 0x43323F, .tag = 0xD219AE,
        .time = 0xFFFFFF, .speed = 0xFFFFFF, .unit = 0xFFFFFF, .gear = 0xA89CB0, .bracket = 0x5A5260,
        .time_font = &font_mb_44, .speed_font = &font_nsb_79, .unit_font = &font_mb_20,
        .time_scale = 256, .speed_scale = 248, .unit_scale = 256,
        .time_y = 131, .speed_y = 200, .unit_y = 253, .gear_y = 312,
        .brackets = true, .rule = 0x6A6A70, .rule_y = 254,
        .needle = {0x9D0B10, 0xD82830, 0xE94045, 0xEF6A45, 0xEFA048, 0xF6EE2D},
    },
    {   // 1：粉白带橙红（38）
        .bg = 0x000008, .zone = {0xFCD8FE, 0xEC3D05, 0xE60006}, .mark = 0x4A0010,
        .ghost_line = 0x2A3050, .ghost_fill = 0x0A0420, .tag = 0xBD0C6E,
        .time = 0xB8B0C0, .speed = 0xF0D8F6, .unit = 0x9890A4, .gear = 0xE8E0EE, .bracket = 0,
        .time_font = &font_shs_40, .speed_font = &font_mb_70, .unit_font = &font_cn_20,
        .time_scale = 238, .speed_scale = 256, .unit_scale = 256,
        .time_y = 131, .speed_y = 204, .unit_y = 247, .gear_y = 321,
        .brackets = false, .rule = 0x2A2838, .rule_y = 257,
        .needle = {0x880733, 0xB0002A, 0xC80018, 0xC4040F, 0xD04A20, 0xE8783F},
    },
};

static int s_pal = CAR_BURST_PAL;
#define P (&PAL[s_pal])

static lv_obj_t *s_root, *s_speed, *s_time, *s_unit, *s_needle;
static float s_needle_deg = 90;
static DIAL_BSS ride_state_t s_last;

// D25：刻度按车型自适应，和 car_pointer 一致。油车：0–8 千转；电车：−2…6 功率刻度（每格 10 kW，负数是动能回收）。
// 车型由 ride_car_kind()（ride_state.h）合成：PID 0x51 燃料类型、电机功率、转速 > 0、车不回转速 PID，
// 都判断不出时沿用上次结果；没接 OBD 时刻度按油车写，指针停在 0。
// 电车功率 OBD 标准里没有（has_ev_kw），读不到时中间大字显示 --、指针不画。
// 粉白款中间的大数字：电车显示功率 kW，油车和没接 OBD 时显示车速 km/h。
static int s_kind = CAR_KIND_NONE;
static lv_obj_t *s_lbl[9];

static void relabel(void)
{
    for (int i = 0; i <= 8; i++)
        if (s_lbl[i]) uk_text(s_lbl[i], "%d", s_kind == CAR_KIND_EV ? i - 2 : i);
    if (s_unit) lv_label_set_text(s_unit, s_pal == 1 && s_kind == CAR_KIND_EV ? "kW" : "km/h");
}

static float deg_of(float v) { return 90.0f + 36.0f * v; }   // v：千转，0 在正下方

static lv_obj_t *label_at(lv_obj_t *p, const lv_font_t *font, uint32_t color, int x, int y, const char *text)
{
    lv_obj_t *l = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, text);
    return l;
}

// 字不许非等比压窄或拉宽，等比也只许 90%–110%。
static void scale_label(lv_obj_t *l, int scale)
{
    lv_obj_set_style_transform_pivot_x(l, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(l, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(l, LV_CLAMP(231, scale, 281), 0);
}

static lv_obj_t *flat_arc(lv_obj_t *p, int r, int w, int start, int sweep, uint32_t c)
{
    lv_obj_t *a = uk_arc(p, r, w, start, sweep, c, c);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_INDICATOR);
    return a;
}

static lv_obj_t *line(lv_obj_t *p, lv_point_precise_t *pts, int n, int w, uint32_t c)
{
    lv_obj_t *l = lv_line_create(p);
    lv_line_set_points(l, pts, n);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(c), 0);
    return l;
}

static void radial_pts(lv_point_precise_t *pt, float deg, float r0, float r1)
{
    float a = deg * PI_F / 180.0f;
    pt[0] = (lv_point_precise_t){UK_C + r0 * cosf(a), UK_C + r0 * sinf(a)};
    pt[1] = (lv_point_precise_t){UK_C + r1 * cosf(a), UK_C + r1 * sinf(a)};
}

// 径向短线：点数组放在静态池里（lv_line 只存指针）
static lv_point_precise_t s_pool[32][2];
static int s_pool_n;
static void radial(lv_obj_t *p, float deg, float r0, float r1, int w, uint32_t c)
{
    if (s_pool_n >= 32) return;
    lv_point_precise_t *pt = s_pool[s_pool_n++];
    radial_pts(pt, deg, r0, r1);
    line(p, pt, 2, w, c);
}

// 档位框四角的括线：每角一横一竖
static lv_point_precise_t s_brk[4][3];
static void brackets(lv_obj_t *p, int x0, int y0, int x1, int y1, int len, uint32_t c)
{
    const int xs[4] = {x0, x1, x0, x1}, ys[4] = {y0, y0, y1, y1};
    for (int i = 0; i < 4; i++) {
        int dx = i % 2 ? -len : len, dy = i < 2 ? len / 2 : -len / 2;
        s_brk[i][0] = (lv_point_precise_t){xs[i] + dx, ys[i]};
        s_brk[i][1] = (lv_point_precise_t){xs[i], ys[i]};
        s_brk[i][2] = (lv_point_precise_t){xs[i], ys[i] + dy};
        line(p, s_brk[i], 3, 2, c);
    }
}

// 指针预先算成一张 ARGB8888 小图（每像素颜色 + 透明度），角度或配色变了才重算，每帧只是贴图。做法同 car_pointer：
// 原来分六段 lv_line 画，每段一个纯色、线宽整数跳，看着是一格一格的色阶。这里按浮点几何逐像素算：
// 离中轴线的距离 → 覆盖率（边缘抗锯齿），离中心的半径 → 颜色（六个色标之间线性插值），线宽 3→7 px 随半径连续变。
// 屏幕是 RGB565（红蓝 32 级、绿 64 级），颜色先用 4×4 有序抖动量化到 565，相邻两级交错排列，色带就看不出来。
static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

static uint8_t dither(float v, int bits, float th)   // v 0..255，按 565 的位数量化后再还原成 8 位
{
    int max = (1 << bits) - 1;
    int lv = (int)floorf(v * max / 255.0f + th);
    lv = lv < 0 ? 0 : lv > max ? max : lv;
    return (uint8_t)((lv * 255 + max / 2) / max);
}

static lv_image_dsc_t s_ndl;   // 图片缓存和图头缓存都关着（LV_CACHE_DEF_SIZE=0），换数据不用清缓存
static int16_t s_ndl_x, s_ndl_y;
static float s_ndl_deg = -1000;
static int s_ndl_pal = -1;

static void needle_render(void)
{
    static const float w0 = 3, w1 = 7;
    static const uint8_t bayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    if (s_ndl_deg == s_needle_deg && s_ndl_pal == s_pal) return;
    s_ndl_deg = s_needle_deg;
    s_ndl_pal = s_pal;
    const float r0 = NEEDLE_R0, r1 = NEEDLE_R1;
    const float a = s_needle_deg * PI_F / 180.0f, dx = cosf(a), dy = sinf(a);
    const float hmax = w1 / 2;
    float ex[2] = {r0, r1}, minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
    for (int i = 0; i < 2; i++)
        for (int j = -1; j <= 1; j += 2) {
            float px = UK_C + ex[i] * dx - j * hmax * dy, py = UK_C + ex[i] * dy + j * hmax * dx;
            minx = fminf(minx, px); maxx = fmaxf(maxx, px);
            miny = fminf(miny, py); maxy = fmaxf(maxy, py);
        }
    int x0 = (int)floorf(minx) - 1, y0 = (int)floorf(miny) - 1;
    int W = (int)ceilf(maxx) + 2 - x0, H = (int)ceilf(maxy) + 2 - y0;
    if (s_ndl.data) {
        lv_free((void *)s_ndl.data);
        s_ndl.data = NULL;
    }
    uint8_t *px = lv_malloc((size_t)W * H * 4);
    if (!px) return;
    const uint32_t *stop = P->needle;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            // 像素中心相对表盘中心：u 沿指针方向（半径），v 离中轴线的距离
            float qx = x0 + x + 0.5f - UK_C, qy = y0 + y + 0.5f - UK_C;
            float u = qx * dx + qy * dy, v = -qx * dy + qy * dx;
            float t = clamp01((u - r0) / (r1 - r0));
            float h = (w0 + (w1 - w0) * t) / 2;
            float cov = clamp01(h + 0.5f - fabsf(v)) * clamp01(u - r0 + 0.5f) * clamp01(r1 - u + 0.5f);
            uint8_t *o = px + ((size_t)y * W + x) * 4;
            if (cov <= 0) {
                o[0] = o[1] = o[2] = o[3] = 0;
                continue;
            }
            // 六个色标均匀铺在全长上（色标 i 在 t = i/5），相邻两个之间线性插值
            float f = t * (NEEDLE_N - 1);
            int k = LV_CLAMP(0, (int)f, NEEDLE_N - 2);
            float c = f - k;
            uint32_t ca = stop[k], cb = stop[k + 1];
            float th = (bayer[((y0 + y) & 3) * 4 + ((x0 + x) & 3)] + 0.5f) / 16.0f;
            o[0] = dither((ca & 0xFF) + ((float)(cb & 0xFF) - (ca & 0xFF)) * c, 5, th);   // 内存里是 B G R A
            o[1] = dither(((ca >> 8) & 0xFF) + ((float)((cb >> 8) & 0xFF) - ((ca >> 8) & 0xFF)) * c, 6, th);
            o[2] = dither(((ca >> 16) & 0xFF) + ((float)((cb >> 16) & 0xFF) - ((ca >> 16) & 0xFF)) * c, 5, th);
            o[3] = (uint8_t)lroundf(cov * 255);
        }
    s_ndl.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_ndl.header.cf = LV_COLOR_FORMAT_ARGB8888;
    s_ndl.header.w = W;
    s_ndl.header.h = H;
    s_ndl.header.stride = W * 4;
    s_ndl.data_size = (uint32_t)W * H * 4;
    s_ndl.data = px;
    s_ndl_x = x0;
    s_ndl_y = y0;
}

static void draw_needle(lv_event_t *e)
{
    needle_render();
    if (!s_ndl.data) return;
    lv_area_t b;
    lv_obj_get_coords(lv_event_get_target(e), &b);
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = &s_ndl;
    lv_area_t a = {b.x1 + s_ndl_x, b.y1 + s_ndl_y, b.x1 + s_ndl_x + s_ndl.header.w - 1,
                   b.y1 + s_ndl_y + s_ndl.header.h - 1};
    lv_draw_image(lv_event_get_layer(e), &d, &a);
}

static void build(lv_obj_t *p)
{
    s_root = p;
    s_pool_n = 0;
    uk_box(p, UK_W, UK_W, 0, P->bg, 0, LV_ALIGN_CENTER, 0, 0);

    // 彩环：0–4 千转（连同 0 往回到空扇区那段）一色，4–6、6–8 各一色
    flat_arc(p, RING_R, RING_W, 54, 180, P->zone[0]);
    flat_arc(p, RING_R, RING_W, 234, 72, P->zone[1]);
    flat_arc(p, RING_R, RING_W, 306, 72, P->zone[2]);
    // 8 千转之后：描边空扇区
    flat_arc(p, RING_R, RING_W, 18, 36, P->ghost_line);
    flat_arc(p, RING_R - 3, RING_W - 6, 19, 34, P->ghost_fill);

    // 整千转刻度：外沿一小段、内沿一段，数字夹在中间
    for (int v = 0; v <= 8; v++) {
        // 数字 8 让开空扇区边线，往橙区里挪 5°
        float d = deg_of(v), a = (d - (v == 8 ? 5 : 0)) * PI_F / 180.0f;
        radial(p, d, 209, RING_R, 2, P->mark);
        radial(p, d, RING_R - RING_W, 169, 2, P->mark);
        s_lbl[v] = label_at(p, &font_mb_44, P->mark, UK_C + (int)lroundf(LABEL_R * cosf(a)),
                            UK_C + (int)lroundf(LABEL_R * sinf(a)), "");
    }

    // 驾驶模式标签：斜放在空扇区里，没有数据显示 --
    lv_obj_t *tag = uk_box(p, 78, 32, 4, P->tag, 0, LV_ALIGN_TOP_LEFT, 392 - 39, 344 - 16);
    lv_obj_set_style_transform_pivot_x(tag, 39, 0);
    lv_obj_set_style_transform_pivot_y(tag, 16, 0);
    lv_obj_set_style_transform_rotation(tag, -530, 0);
    lv_obj_t *tl = uk_label(tag, &font_cnb_20, 0xFFFFFF, LV_ALIGN_CENTER, 0, 0);
    lv_label_set_text(tl, "--");

    s_time = label_at(p, P->time_font, P->time, UK_C, P->time_y, "--:--");
    scale_label(s_time, P->time_scale);
    s_speed = label_at(p, P->speed_font, P->speed, UK_C, P->speed_y, "--");
    scale_label(s_speed, P->speed_scale);
    s_unit = label_at(p, P->unit_font, P->unit, UK_C - 1, P->unit_y, "km/h");
    scale_label(s_unit, P->unit_scale);
    relabel();
    // 单位两边各一道灰短线（41 左边一道被手指挡住，按 38 补上）
    static lv_point_precise_t rules[2][2][2];
    lv_point_precise_t r0[2][2] = {{{164, P->rule_y}, {196, P->rule_y}}, {{270, P->rule_y}, {302, P->rule_y}}};
    memcpy(rules[s_pal], r0, sizeof r0);
    line(p, rules[s_pal][0], 2, 2, P->rule);
    line(p, rules[s_pal][1], 2, 2, P->rule);
    if (P->brackets) brackets(p, 200, 284, 263, 345, 9, P->bracket);
    s_gear = label_at(p, &font_cn_32, P->gear, UK_C, P->gear_y, "--");

    // 短指针：从中心盘伸进彩环，里端暗红、外端黄，颜色和线宽都连续变（见 draw_needle）
    s_needle = lv_obj_create(p);
    lv_obj_remove_style_all(s_needle);
    lv_obj_remove_flag(s_needle, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_needle, UK_W, UK_W);
    lv_obj_add_event_cb(s_needle, draw_needle, LV_EVENT_DRAW_MAIN, NULL);
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    // 中间框：油车（和没接 OBD 时）显示档位；电车显示驾驶模式。都没数据「--」。车型见下面 ride_car_kind
    int kind_now = ride_car_kind(s, s_kind);
    if (kind_now == CAR_KIND_EV) uk_text(s_gear, "%s", s->has_ev_mode && s->ev_mode[0] ? s->ev_mode : "--");
    else if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    s_last = *s;
    struct tm tm;
    if (sys_clock(&tm)) uk_text(s_time, "%02d:%02d", tm.tm_hour, tm.tm_min);
    else uk_text(s_time, "--:--");

    int kind = ride_car_kind(s, s_kind);
    if (kind != s_kind) {
        s_kind = kind;
        relabel();
    }
    bool show = true;
    if (s_kind == CAR_KIND_EV) {
        // 刻度位置 v（0–8）对应 −20…60 kW；读不到功率不画指针
        show = s->has_ev_kw;
        s_needle_deg = deg_of(LV_CLAMP(0.0f, s->ev_kw / 10.0f + 2.0f, 8.0f));
    } else {
        int rpm = s_kind == CAR_KIND_ICE && s->has_rpm ? LV_CLAMP(0, s->rpm, MAX_RPM) : 0;   // 车不回转速：指针停 0
        s_needle_deg = deg_of(rpm / 1000.0f);
    }
    uk_show(s_needle, show);
    lv_obj_invalidate(s_needle);

    if (s_pal == 1 && s_kind == CAR_KIND_EV) uk_text(s_speed, s->has_ev_kw ? "%d" : "--", (int)lroundf(s->ev_kw));
    else uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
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
    lv_obj_clean(s_root);
    build(s_root);
    update(&s_last);
}

const dial_t dial_car_burst = {"burst", create, update, NULL, tap, DIAL_MAIN, &s_pal, 2};
