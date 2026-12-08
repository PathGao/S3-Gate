// 汽车 · 经典指针盘：一圈 10 格刻度（每格 36°，0 在正下方），指针指转速（千转）；中间车速、分隔线、时间、档位框。
// 刻度是转速 0..8 千转。右侧橙色段随油量/电量从下往上填。
// 两套配色，点一下屏幕切换：0 = 深色表圈，1 = 白表圈（带驾驶模式标签，没有数据显示 --）。
// 预览默认画第 0 套；第 1 套用 -DCAR_POINTER_PAL=1 编译出图。
#include <math.h>
#include <string.h>
#include <time.h>
#include "uk.h"
#include "app.h"
#include "sys.h"
static lv_obj_t *s_gear;

#ifndef CAR_POINTER_PAL
#define CAR_POINTER_PAL 0
#endif

#define PI_F 3.14159265f

enum { MAX_RPM = 8000 };

typedef struct {
    bool white;                     // 白表圈款式
    uint32_t bg, face;              // 屏幕底色、中心盘
    uint32_t label, speed, unit, time, gear, gear_box, gear_line, divider;
    uint32_t fuel_track, fuel_on;   // 油量段底色、点亮色
    int fuel_r, fuel_w, fuel_a0, fuel_sweep;   // 油量段：外半径、宽、起止角
    int label_r, label_scale, speed_scale, speed_space, time_space, time_scale;
    int speed_x, speed_y, unit_x, unit_y, div_y, time_x, time_y, gear_x, gear_y;
    float needle_r[4];             // 指针内端、（旧分段界，未用）、外端半径
} pal_t;

static const pal_t PAL[2] = {
    {   // 0：深色表圈，橙色油量段在表圈上（6–8 千转位置）
        .white = false, .bg = 0x050404, .face = 0x050404,
        .label = 0xE8E8EA, .speed = 0xF2F2F4, .unit = 0xC8C8CA, .time = 0xE0E0E2,
        .gear = 0xF0F0F2, .gear_box = 0x0C0A0A, .gear_line = 0x2E2C2C, .divider = 0x48484A,
        .fuel_track = 0xAC6E55, .fuel_on = 0xF0A888,
        .fuel_r = 232, .fuel_w = 30, .fuel_a0 = 306, .fuel_sweep = 72,
        .label_r = 188, .label_scale = 277, .speed_scale = 264, .speed_space = 6, .time_space = 5, .time_scale = 269,
        .speed_x = 232, .speed_y = 140, .unit_x = 235, .unit_y = 181, .div_y = 197,
        .time_x = 237, .time_y = 233, .gear_x = UK_C, .gear_y = 344,
        .needle_r = {78, 110, 150, 207},   // 指针从半径 78 亮起，尖端停在表圈内沿（约 209）
    },
    {   // 1：白表圈，黑色中心盘，橙色油量扇区占满白圈宽度（7–8 千转位置）
        .white = true, .bg = 0xF7F9FC, .face = 0x020202,
        .label = 0x3C3C3E, .speed = 0xF2F2F4, .unit = 0xC0C0C2, .time = 0xC8C8CA,
        .gear = 0xF0F0F2, .gear_box = 0x0A0A0A, .gear_line = 0x2A2A2A, .divider = 0x48484A,
        .fuel_track = 0xE2D4CE, .fuel_on = 0xF8926A,
        .fuel_r = 217, .fuel_w = 80, .fuel_a0 = 328, .fuel_sweep = 50,
        .label_r = 184, .label_scale = 281, .speed_scale = 246, .speed_space = 3, .time_space = 4, .time_scale = 256,
        .speed_x = 235, .speed_y = 145, .unit_x = 236, .unit_y = 183, .div_y = 197,
        .time_x = 234, .time_y = 231, .gear_x = UK_C, .gear_y = 332,
        .needle_r = {68, 120, 137, 196},
    },
};

static int s_pal = CAR_POINTER_PAL;
#define P (&PAL[s_pal])

static lv_obj_t *s_root, *s_speed, *s_time, *s_fuel, *s_needle;
static float s_needle_deg = 90;

// D25：刻度按车型自适应。油车：0–8 千转；电车：−2…6 功率刻度（每格 10 kW，负数是动能回收）。
// 车型由 ride_car_kind()（ride_state.h）合成：PID 0x51 燃料类型、电机功率、转速 > 0、车不回转速 PID，
// 都判断不出时沿用上次结果；没接 OBD 时刻度按油车写，指针停在 0。
// 电车功率 OBD 标准里没有（has_ev_kw），读不到时指针不画。
static int s_kind = CAR_KIND_NONE;
static lv_obj_t *s_lbl[9];

static void relabel(void)
{
    for (int i = 0; i <= 8; i++)
        if (s_lbl[i]) uk_text(s_lbl[i], "%d", s_kind == CAR_KIND_EV ? i - 2 : i);
}
static DIAL_BSS ride_state_t s_last;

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

static lv_obj_t *line(lv_obj_t *p, lv_point_precise_t *pts, int n, int w, uint32_t c, bool round)
{
    lv_obj_t *l = lv_line_create(p);
    lv_line_set_points(l, pts, n);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(c), 0);
    lv_obj_set_style_line_rounded(l, round, 0);
    return l;
}

static void radial_pts(lv_point_precise_t *pt, float deg, float r0, float r1)
{
    float a = deg * PI_F / 180.0f;
    pt[0] = (lv_point_precise_t){UK_C + r0 * cosf(a), UK_C + r0 * sinf(a)};
    pt[1] = (lv_point_precise_t){UK_C + r1 * cosf(a), UK_C + r1 * sinf(a)};
}

// 径向短线：点数组放在静态池里（lv_line 只存指针）
static lv_point_precise_t s_pool[96][2];
static int s_pool_n;
static void radial(lv_obj_t *p, float deg, float r0, float r1, int w, uint32_t c)
{
    if (s_pool_n >= 96) return;
    lv_point_precise_t *pt = s_pool[s_pool_n++];
    radial_pts(pt, deg, r0, r1);
    line(p, pt, 2, w, c, false);
}

static void dot_at(lv_obj_t *p, float deg, float r, int rad, uint32_t c)
{
    float a = deg * PI_F / 180.0f;
    int x = (int)lroundf(UK_C + r * cosf(a)), y = (int)lroundf(UK_C + r * sinf(a));
    uk_dot(p, rad, c, LV_ALIGN_TOP_LEFT, x - rad, y - rad);
}

// 指针预先算成一张 ARGB8888 小图（每像素颜色 + 透明度），角度变了才重算，每帧只是贴图。
// 不用 lv_draw_line 分段画，原因有三（都是「断层」的来源）：
//   1. 分段画每段是一个纯色，32 段就是 32 个色块，亮度一格一格跳；
//   2. 线宽只能是整数，2→5 px 中间有三次 1 px 的突变；
//   3. 固件 LV_USE_FLOAT=0，线段端点只收整数像素，接近水平时各段上下错开半像素，边缘成锯齿。
// 这里按浮点几何逐像素算：离中轴线的距离 → 覆盖率（边缘抗锯齿），离中心的半径 → 亮度（连续渐变），
// 线宽随半径连续变化。屏幕是 RGB565（红蓝 5 位、绿 6 位，每通道只有 32/64 级），
// 长渐变在相邻两级之间会出现 3–4 px 宽的色带；颜色先用 4×4 有序抖动量化到 565，相邻两级交错排列，色带就看不出来。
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
    static const uint32_t from[2] = {0x26262A, 0x40444E}, to[2] = {0xF2F2F6, 0xB0B8C8};
    static const float w0[2] = {2, 2}, w1[2] = {5, 4};
    static const float bright[2] = {0.56f, 0.75f};   // 亮度在全长的这个比例处升到最亮，再往外保持
    static const bool ease[2] = {false, true};
    static const uint8_t bayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    if (s_ndl_deg == s_needle_deg && s_ndl_pal == s_pal) return;
    s_ndl_deg = s_needle_deg;
    s_ndl_pal = s_pal;
    const float r0 = P->needle_r[0], r1 = P->needle_r[3];
    const float a = s_needle_deg * PI_F / 180.0f, dx = cosf(a), dy = sinf(a);
    const float hmax = w1[s_pal] / 2;
    float ex[2] = {r0, r1 + hmax}, minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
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
    uint32_t cf = from[s_pal], ct = to[s_pal];
    float fr = (cf >> 16) & 0xFF, fg = (cf >> 8) & 0xFF, fb = cf & 0xFF;
    float tr = (ct >> 16) & 0xFF, tg = (ct >> 8) & 0xFF, tb = ct & 0xFF;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            // 像素中心相对表盘中心：u 沿指针方向（半径），v 离中轴线的距离
            float qx = x0 + x + 0.5f - UK_C, qy = y0 + y + 0.5f - UK_C;
            float u = qx * dx + qy * dy, v = -qx * dy + qy * dx;
            float t = clamp01((u - r0) / (r1 - r0));
            float h = (w0[s_pal] + (w1[s_pal] - w0[s_pal]) * t) / 2;
            float cov;
            if (u > r1) cov = clamp01(h + 0.5f - sqrtf((u - r1) * (u - r1) + v * v));   // 外端圆头
            else cov = clamp01(h + 0.5f - fabsf(v)) * clamp01(u - r0 + 0.5f);
            uint8_t *o = px + ((size_t)y * W + x) * 4;
            if (cov <= 0) {
                o[0] = o[1] = o[2] = o[3] = 0;
                continue;
            }
            float c = clamp01(t / bright[s_pal]);
            if (ease[s_pal]) c = c * c * (3 - 2 * c);
            float th = (bayer[((y0 + y) & 3) * 4 + ((x0 + x) & 3)] + 0.5f) / 16.0f;
            o[0] = dither(fb + (tb - fb) * c, 5, th);   // ARGB8888 在内存里是 B G R A
            o[1] = dither(fg + (tg - fg) * c, 6, th);
            o[2] = dither(fr + (tr - fr) * c, 5, th);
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

static void build_dark(lv_obj_t *p)
{
    // 表圈：深灰宽带，内沿一圈灰边，再往里两道细圈
    flat_arc(p, 233, 24, 0, 360, 0x222322);
    flat_arc(p, 210, 6, 0, 360, 0x5C5C5C);
    flat_arc(p, 203, 2, 0, 360, 0x3A3A3A);
    flat_arc(p, 197, 2, 0, 360, 0x262626);
    // 油量段：底色整段，点亮部分从 8 千转那头往上长
    flat_arc(p, P->fuel_r, P->fuel_w, P->fuel_a0, P->fuel_sweep, P->fuel_track);
    s_fuel = flat_arc(p, P->fuel_r, P->fuel_w, P->fuel_a0, P->fuel_sweep, P->fuel_on);
    // 表圈刻度：整格白长线，半格白短线，四分之一格白点；0–8 以外的两格只有暗线
    for (int k = 0; k < 40; k++) {
        float v = k / 4.0f, d = deg_of(v);
        bool active = k <= 32, on_fuel = k > 24 && k < 32;
        if (k % 4 == 0) {
            radial(p, d, 207, 233, 3, active ? 0xE8E8EA : 0x4A504A);
        } else if (k % 2 == 0) {
            radial(p, d, 216, 229, 2, !active ? 0x4A504A : on_fuel ? 0x6A3020 : 0xE0E0E2);
        } else if (active) {
            dot_at(p, d, 220.5f, 2, on_fuel ? 0x6A3020 : 0xC8C8CA);
        }
    }
}

static void build_white(lv_obj_t *p)
{
    flat_arc(p, 233, 15, 0, 360, 0x1E1E1E);
    // 油量扇区：浅灰底，点亮部分橙色；下面接一段灰扇区放驾驶模式标签
    flat_arc(p, P->fuel_r, P->fuel_w, P->fuel_a0, P->fuel_sweep, P->fuel_track);
    s_fuel = flat_arc(p, P->fuel_r, P->fuel_w, P->fuel_a0, P->fuel_sweep, P->fuel_on);
    flat_arc(p, P->fuel_r, P->fuel_w, 18, 36, 0xC0C2C4);
    // 中心黑盘带一圈软阴影
    lv_obj_t *disc = uk_dot(p, 137, P->face, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_shadow_width(disc, 18, 0);
    lv_obj_set_style_shadow_color(disc, lv_color_hex(0x9098A0), 0);
    lv_obj_set_style_shadow_opa(disc, LV_OPA_60, 0);
    // 整格刻度：外段贴黑圈，内段贴中心盘，数字夹在中间；半格浅灰短线
    for (int k = 0; k < 20; k++) {
        float d = deg_of(k / 2.0f);
        if (k == 16 || k == 18) {
            radial(p, d, 137, 218, 3, 0x2A2A2C);   // 灰扇区两条边线贯通整圈
        } else if (k % 2 == 0) {
            radial(p, d, 202, 214, 4, 0x3A3A3C);
            radial(p, d, 140, 165, 4, 0x3A3A3C);
        } else {
            radial(p, d, 178, 192, 2, 0xC8C8CA);
        }
    }
    // 驾驶模式标签：粉色斜块，没有数据显示 --
    lv_obj_t *tag = uk_box(p, 94, 34, 4, 0xB84C6A, 0, LV_ALIGN_TOP_LEFT, 390 - 47, 343 - 17);
    lv_obj_set_style_transform_pivot_x(tag, 47, 0);
    lv_obj_set_style_transform_pivot_y(tag, 17, 0);
    lv_obj_set_style_transform_rotation(tag, -556, 0);
    lv_obj_t *tl = uk_label(tag, &font_cnb_20, 0xFFFFFF, LV_ALIGN_CENTER, 0, 0);
    lv_label_set_text(tl, "--");
}

static void build(lv_obj_t *p)
{
    s_root = p;
    s_pool_n = 0;
    uk_box(p, UK_W, UK_W, 0, P->bg, 0, LV_ALIGN_CENTER, 0, 0);
    if (P->white) build_white(p);
    else build_dark(p);

    for (int v = 0; v <= 8; v++) {
        // 白表圈款最后一个数字让开边线，往橙区里挪 6°
        float a = (deg_of(v) - (P->white && v == 8 ? 6 : 0)) * PI_F / 180.0f;
        s_lbl[v] = label_at(p, &font_ox4_34, P->label, UK_C + (int)lroundf(P->label_r * cosf(a)),
                            UK_C + (int)lroundf(P->label_r * sinf(a)), "");
        scale_label(s_lbl[v], P->label_scale);
    }
    relabel();

    // 指针：一整根，从中心那头的暗色连续渐变到外端的亮色，线宽也从细到粗连续变（见 draw_needle）
    s_needle = lv_obj_create(p);
    lv_obj_remove_style_all(s_needle);
    lv_obj_remove_flag(s_needle, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_needle, UK_W, UK_W);
    lv_obj_add_event_cb(s_needle, draw_needle, LV_EVENT_DRAW_MAIN, NULL);

    s_speed = label_at(p, &font_lato_60d, P->speed, P->speed_x, P->speed_y, "--");
    lv_obj_set_style_text_letter_space(s_speed, P->speed_space, 0);
    scale_label(s_speed, P->speed_scale);
    label_at(p, &font_cn_14, P->unit, P->unit_x, P->unit_y, "km/h");
    // 分隔线：横线两头往下弯
    static lv_point_precise_t dv[2][8];
    int y = P->div_y;
    lv_point_precise_t d0[8] = {{98, y + 8}, {100, y + 4}, {104, y + 1}, {110, y},
                                {356, y}, {362, y + 1}, {366, y + 4}, {368, y + 8}};
    memcpy(dv[s_pal], d0, sizeof d0);
    line(p, dv[s_pal], 8, 2, P->divider, true);
    s_time = label_at(p, &font_ox4_31, P->time, P->time_x, P->time_y, "--:--");
    lv_obj_set_style_text_letter_space(s_time, P->time_space, 0);
    scale_label(s_time, P->time_scale);

    lv_obj_t *gb = uk_box(p, 50, 62, 10, P->gear_box, 0, LV_ALIGN_TOP_LEFT, P->gear_x - 25, P->gear_y - 33);
    lv_obj_set_style_border_width(gb, 2, 0);
    lv_obj_set_style_border_color(gb, lv_color_hex(P->gear_line), 0);
    s_gear = label_at(p, &font_cn_32, P->gear, P->gear_x, P->gear_y, "--");
    scale_label(s_gear, 281);
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    s_last = *s;
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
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

    int fuel = s->obd_connected && s->has_fuel ? LV_CLAMP(0, s->fuel_pct, 100) : 0;
    int on = P->fuel_sweep * fuel / 100;
    uk_show(s_fuel, on > 0);
    if (on > 0) {
        lv_arc_set_rotation(s_fuel, P->fuel_a0 + P->fuel_sweep - on);
        lv_arc_set_bg_angles(s_fuel, 0, on);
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
    lv_obj_clean(s_root);
    build(s_root);
    update(&s_last);
}

const dial_t dial_car_pointer = {"pointer", create, update, NULL, tap, DIAL_MAIN, &s_pal, 2};
