// 汽车 · 法拉利刻度车速：0–240 刻度、中间车速、底部 E–F 油量弧。
// 两套配色，点一下屏幕切换：0 = 白刻度绿油量弧，1 = 红刻度红油量弧（
// 行驶中外圈从 0 扫红带、短橙指针指到车速）。
#include "uk.h"
#include "app.h"
#include <math.h>
static lv_obj_t *s_range;

#define C_BG          0x030207
#define C_SPEED       0xFADAEA
#define C_WHITE       0xEDD2E0
#define C_FINE        0xAA949F
#define C_UNIT        0xBFA4B0
#define C_INNER       0xA8959E
#define C_FUEL        0x94EFA6
#define C_RANGE       0xB3EAC4
#define C_TRACK       0x795567
#define C_RED         0xDF1054
#define C_EMPTY       0xC2245A

typedef struct {
    uint32_t bg, speed, tick, tick_minor, label, fine, unit, inner, fuel, track, range;
    uint32_t e_mark, e_txt, mark, f_txt, half;
    bool needle;                     // 外圈红扫带 + 短指针
    uint32_t band, needle_out, needle_in;
} pal_t;

static const pal_t PAL[2] = {
    {C_BG, C_SPEED, C_WHITE, C_WHITE, C_WHITE, C_FINE, C_UNIT, C_INNER, C_FUEL, C_TRACK, C_RANGE,
     C_RED, C_EMPTY, C_WHITE, C_WHITE, C_WHITE, false, 0, 0, 0},
    {C_BG, 0xF8D4C6, 0xD86676, 0xF0C4CC, 0xDC7A7E, 0x9C5060, 0xE8A0B0, 0xAC4C5E, 0xE4545A, 0xD02A36, 0xA0C4AC,
     0xF8D2D8, 0xDCB6C0, 0xF8D2D8, 0xE2C2C8, 0xECCEC8, true, 0xD83848, 0xEC4020, 0xFA6A22},
};

static int s_pal;
static lv_obj_t *s_root, *s_band, *s_needle[2];
static lv_point_precise_t s_needle_pts[2][2];
static DIAL_BSS ride_state_t s_last;

enum {
    SCALE_X = 236, SCALE_Y = 243, SCALE_START = 161, SCALE_SWEEP = 221,
    FUEL_X = 231, FUEL_Y = 241, FUEL_START = 47, FUEL_SWEEP = 85
};

static lv_obj_t *s_speed, *s_fuel_arc;

/*
 * 刻度画成预先算好的 A8 小图（每像素一个透明度），不用 lv_draw_line。
 * 原因：固件 LV_USE_FLOAT=0，lv_draw_line 的端点只收整数像素，9 px 长的细刻度两端各被
 * 取整最多 0.5 px，方向能偏 4–6°，相邻两根还会落到同一个角度；粗细也会忽宽忽窄。
 * 这里按浮点几何对每个像素算覆盖率（离刻度中心线的距离 → 0..255），只在建表盘时算一次，
 * 之后每帧只是贴图，颜色在贴图时用 recolor 上。
 */
enum { K_FINE, K_MAJOR, K_MINOR, K_E, K_MARK };

typedef struct {
    lv_image_dsc_t dsc;
    int16_t x, y;
    uint8_t kind;
} spr_t;

#define N_FINE 121
#define N_SCALE 25
#define N_FUEL 5
static DIAL_BSS spr_t s_spr[N_FINE + N_SCALE + N_FUEL];
static int s_nspr;

static float cover(float d)   // d = 到边缘的有符号距离（里面为正），按 1 px 宽过渡
{
    float c = d + 0.5f;
    return c < 0 ? 0 : c > 1 ? 1 : c;
}

static void make_spr(spr_t *s, float cx, float cy, float deg, float r0, float r1,
                     float w, bool round, uint8_t kind)
{
    float a = deg * (3.14159265f / 180.0f), dx = cosf(a), dy = sinf(a), h = w / 2;
    float ext = round ? h : 0;
    float ex[2] = {r0 - ext, r1 + ext}, minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
    for (int i = 0; i < 2; i++)
        for (int j = -1; j <= 1; j += 2) {
            float px = cx + ex[i] * dx - j * h * dy, py = cy + ex[i] * dy + j * h * dx;
            minx = fminf(minx, px); maxx = fmaxf(maxx, px);
            miny = fminf(miny, py); maxy = fmaxf(maxy, py);
        }
    int x0 = (int)floorf(minx) - 1, y0 = (int)floorf(miny) - 1;
    int W = (int)ceilf(maxx) + 1 - x0 + 1, H = (int)ceilf(maxy) + 1 - y0 + 1;
    uint8_t *px = lv_malloc((size_t)W * H);
    if (!px) return;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            float qx = x0 + x - cx, qy = y0 + y - cy;
            float u = qx * dx + qy * dy, v = -qx * dy + qy * dx, c;
            if (round) {
                float uc = u < r0 ? r0 : u > r1 ? r1 : u;
                c = cover(h - sqrtf((u - uc) * (u - uc) + v * v));
            } else {
                c = cover(h - fabsf(v)) * cover(fminf(u - r0, r1 - u));
            }
            px[y * W + x] = (uint8_t)lroundf(c * 255);
        }
    s->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s->dsc.header.cf = LV_COLOR_FORMAT_A8;
    s->dsc.header.w = W;
    s->dsc.header.h = H;
    s->dsc.header.stride = W;
    s->dsc.data_size = (uint32_t)W * H;
    s->dsc.data = px;
    s->x = x0;
    s->y = y0;
    s->kind = kind;
    s_nspr++;
}

static void sprites_init(void)   // 几何和配色无关，只算一次，常驻
{
    if (s_nspr) return;
    for (int i = 0; i < N_FINE; i++)
        make_spr(&s_spr[s_nspr], SCALE_X, SCALE_Y, SCALE_START + (float)SCALE_SWEEP * i / 120,
                 168, 177, 2, false, K_FINE);
    for (int i = 0; i <= 24; ++i) {
        bool major = i % 2 == 0;
        make_spr(&s_spr[s_nspr], SCALE_X, SCALE_Y, SCALE_START + (float)SCALE_SWEEP * i / 24,
                 major ? 152 : 160, major ? 164 : 165, major ? 6 : 4, true, major ? K_MAJOR : K_MINOR);
    }
    static const struct { float deg, r0, r1, w; uint8_t kind; } fuel[N_FUEL] = {
        {135, 158, 177, 5, K_E}, {46, 164, 182, 5, K_MARK}, {68, 162, 180, 3, K_MARK},
        {90, 161, 179, 5, K_MARK}, {112, 161, 179, 3, K_MARK},
    };
    for (int i = 0; i < N_FUEL; i++)
        make_spr(&s_spr[s_nspr], FUEL_X, FUEL_Y, fuel[i].deg, fuel[i].r0, fuel[i].r1, fuel[i].w,
                 false, fuel[i].kind);
}

static void sprites_draw(lv_event_t *e)
{
    const pal_t *P = &PAL[s_pal];
    bool fine = lv_event_get_user_data(e) != NULL;
    lv_area_t b;
    lv_obj_get_coords(lv_event_get_target(e), &b);
    lv_layer_t *layer = lv_event_get_layer(e);
    for (int i = 0; i < s_nspr; i++) {
        const spr_t *s = &s_spr[i];
        if ((s->kind == K_FINE) != fine) continue;
        uint32_t c = s->kind == K_FINE ? P->fine : s->kind == K_MAJOR ? P->tick
                   : s->kind == K_MINOR ? P->tick_minor : s->kind == K_E ? P->e_mark : P->mark;
        lv_draw_image_dsc_t d;
        lv_draw_image_dsc_init(&d);
        d.src = &s->dsc;
        d.recolor = lv_color_hex(c);
        d.recolor_opa = LV_OPA_COVER;
        lv_area_t a = {b.x1 + s->x, b.y1 + s->y, b.x1 + s->x + s->dsc.header.w - 1,
                       b.y1 + s->y + s->dsc.header.h - 1};
        lv_draw_image(layer, &d, &a);
    }
}

static lv_obj_t *sprites_obj(lv_obj_t *p, bool fine)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, UK_W, UK_W);
    lv_obj_center(o);
    lv_obj_add_event_cb(o, sprites_draw, LV_EVENT_DRAW_MAIN, fine ? (void *)1 : NULL);
    return o;
}

static lv_obj_t *label(lv_obj_t *p, const lv_font_t *font, uint32_t color,
                       int x, int y, const char *text)
{
    lv_obj_t *obj = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(obj, text);
    return obj;
}

/* Uniform only: 230..282 (90%..110%). */
static void scale_label(lv_obj_t *obj, int scale)
{
    lv_obj_set_style_transform_pivot_x(obj, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(obj, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(obj, scale, 0);
}

static void speed_weight_draw(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t area;
    lv_obj_get_content_coords(obj, &area);
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    lv_obj_init_draw_label_dsc(obj, LV_PART_MAIN, &d);
    d.text = lv_label_get_text(obj);

    /* Add one pixel per side to the lighter, prescribed Lato bitmap. */
    lv_area_move(&area, -1, 0);
    lv_draw_label(layer, &d, &area);
    lv_area_move(&area, 2, 0);
    lv_draw_label(layer, &d, &area);
}

static lv_obj_t *needle_line(lv_obj_t *p, uint32_t c)
{
    lv_obj_t *l = lv_line_create(p);
    lv_obj_set_pos(l, 0, 0);
    lv_obj_set_size(l, UK_W, UK_W);
    lv_obj_set_style_line_width(l, 6, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(c), 0);
    return l;
}

static void build(lv_obj_t *p)
{
    const pal_t *P = &PAL[s_pal];
    s_root = p;
    s_band = s_needle[0] = s_needle[1] = NULL;
    uk_bg(p, P->bg);
    sprites_init();
    sprites_obj(p, true);   // 细刻度

    if (P->needle) {
        // 行驶中外圈从 0 扫到车速的红带
        s_band = uk_arc(p, 182, 5, SCALE_START, 1, P->band, P->band);
        lv_obj_align(s_band, LV_ALIGN_CENTER, SCALE_X - UK_C, SCALE_Y - UK_C);
        lv_obj_set_style_arc_rounded(s_band, false, LV_PART_MAIN);
        uk_show(s_band, false);
    }

    lv_obj_t *inner = uk_arc(p, 94, 3, 158, 231, P->inner, P->inner);
    lv_obj_align(inner, LV_ALIGN_CENTER, SCALE_X - UK_C, SCALE_Y - UK_C);
    lv_obj_set_style_arc_rounded(inner, false, LV_PART_MAIN);

    s_fuel_arc = uk_arc(p, 180, 10, FUEL_START, FUEL_SWEEP, P->track, P->fuel);
    lv_obj_align(s_fuel_arc, LV_ALIGN_CENTER, FUEL_X - UK_C, FUEL_Y - UK_C);
    lv_arc_set_mode(s_fuel_arc, LV_ARC_MODE_REVERSE);
    lv_obj_set_style_arc_rounded(s_fuel_arc, false, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(s_fuel_arc, false, LV_PART_INDICATOR);

    sprites_obj(p, false);  // 长短刻度和油量弧上的刻

    static const struct {
        const char *text;
        int x, y;
    } scale[] = {
        {"0", 108, 285}, {"40", 113, 200}, {"80", 160, 137}, {"120", 241, 110},
        {"160", 318, 141}, {"200", 353, 207}, {"240", 349, 291},
    };
    for (unsigned i = 0; i < sizeof(scale) / sizeof(scale[0]); ++i) {
        scale_label(label(p, &font_rcb_30, P->label, scale[i].x, scale[i].y, scale[i].text), 252);
    }

    if (P->needle) {
        // 短指针：从外圈刻度到内弧，外段红橙、内段橙
        s_needle[0] = needle_line(p, P->needle_out);
        s_needle[1] = needle_line(p, P->needle_in);
    }

    s_speed = label(p, &font_lato_88, P->speed, 236, 233, "--");
    scale_label(s_speed, 232);
    lv_obj_add_event_cb(s_speed, speed_weight_draw, LV_EVENT_DRAW_MAIN, NULL);
    scale_label(label(p, &font_mb_20, P->unit, 236, 285, "km/h"), 230);

    scale_label(label(p, &font_mb_20, P->e_txt, 132, 341, "E"), 280);
    label(p, &font_mb_20, P->f_txt, 335, 346, "F");
    scale_label(label(p, &font_mb_20, P->half, 232, 383, "1/2"), 231);
    s_range = label(p, &font_mb_28, P->range, 233, 353, "-- km");
    scale_label(s_range, 231);
}

static void create(lv_obj_t *p)
{
    build(p);
}

static void needle_set(int i, float deg, float r0, float r1)
{
    float a = deg * (3.14159265f / 180.0f);
    s_needle_pts[i][0] = (lv_point_precise_t){SCALE_X + r0 * cosf(a), SCALE_Y + r0 * sinf(a)};
    s_needle_pts[i][1] = (lv_point_precise_t){SCALE_X + r1 * cosf(a), SCALE_Y + r1 * sinf(a)};
    lv_line_set_points(s_needle[i], s_needle_pts[i], 2);
}

static void update(const ride_state_t *s)
{
    // 续航 km，没有数据「-- km」
    if (s->range_km >= 0) uk_text(s_range, "%d km", s->range_km);
    else uk_text(s_range, "-- km");
    s_last = *s;
    /* Three Lato digits are the widest that fit inside the inner arc. */
    int v = uk_speed(s);
    uk_text(s_speed, uk_speed_ok(s) && v >= 0 && v <= 999 ? "%d" : "--", v);
    uk_arc_set(s_fuel_arc, s->has_fuel ? s->fuel_pct * 10 : 0);

    if (PAL[s_pal].needle) {
        // 停车（0 km/h 或无车速）时不画指针和扫带，和 21 一样
        int kmh = uk_speed_ok(s) ? LV_CLAMP(0, v, 240) : 0;
        float span = (float)SCALE_SWEEP * kmh / 240;
        uk_show(s_band, kmh > 0);
        uk_show(s_needle[0], kmh > 0);
        uk_show(s_needle[1], kmh > 0);
        if (kmh > 0) {
            lv_arc_set_bg_angles(s_band, 0, LV_MAX(1, (int)lroundf(span)));
            float deg = SCALE_START + span;
            needle_set(0, deg, 136, 181);
            needle_set(1, deg, 88, 136);
        }
    }
}

static void tap(int x, int y)
{
    (void)x;
    (void)y;
    s_pal = (s_pal + 1) % 2;
    lv_obj_clean(s_root);
    build(s_root);
    update(&s_last);
}

const dial_t dial_car_needle = {"needle", create, update, NULL, tap, DIAL_MAIN, &s_pal, 2};
