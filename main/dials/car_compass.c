// 汽车 · 红色夜间罗盘：红色细外圈，72 个白点组成的刻度圈随航向转（北方那颗大一点），
// 圈内 N/E/S/W，中间大号圆点阵方位字母和角度。
// 红外圈的圆心比屏心略偏左下。
// 字都是 5×7 圆点阵：大字点距 14、点径 12；小字点距 3、点径 6（点比点距大，笔画连成粗线）。
// 航向只有手机导航发来的 pos_hdg（pos_ok 时）；没有时方位和角度显示「--」，刻度圈北朝上。
#include <math.h>
#include <string.h>
#include "uk.h"
#include "app.h"

#define C_BG    0x050306
#define C_RED   0xD41444
#define C_GLOW  0x38040F
#define C_DOT   0xFFFFFF

enum {
    RING_N = 72, RING_R = 177, RING_D = 7, NORTH_D = 12,   // 刻度点圈：半径、点径、北点点径
    CARD_R = 152,                                        // N/E/S/W 字母中心半径
    BIG_PITCH = 14, BIG_D = 12, BIG_Y = 214,             // 中间方位字母
    SMALL_PITCH = 3, SMALL_D = 6, DEG_Y = 288,           // 小字和角度
};

// 5×7 点阵：每行 w 位，高位在左。'o' 是度数符号（3 列宽）
static const struct { char c; uint8_t w; uint8_t row[7]; } GLYPHS[] = {
    {'0', 5, {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
    {'1', 5, {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'2', 5, {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}},
    {'3', 5, {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}},
    {'4', 5, {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}},
    {'5', 5, {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}},
    {'6', 5, {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}},
    {'7', 5, {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},
    {'8', 5, {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}},
    {'9', 5, {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}},
    {'-', 5, {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}},
    {'N', 5, {0x11, 0x19, 0x15, 0x15, 0x13, 0x11, 0x11}},
    {'E', 5, {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}},
    {'S', 5, {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}},
    {'W', 5, {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A}},
    {'o', 3, {0x07, 0x05, 0x07, 0x00, 0x00, 0x00, 0x00}},
};

// 一段圆点阵文字：一个对象，自己画点
typedef struct {
    char t[16];
    uint8_t pitch, d;
    int16_t cx, cy;   // 中心
} dm_t;

static dm_t s_dm_card[4], s_dm_big, s_dm_deg;
static lv_obj_t *s_ring[RING_N], *s_card[4], *s_big, *s_deg;
static int s_hdg = -2;   // 上次画的航向，-1 = 没有

static int glyph_at(char c)
{
    for (int i = 0; i < (int)(sizeof GLYPHS / sizeof GLYPHS[0]); i++)
        if (GLYPHS[i].c == c) return i;
    return 10;   // 不认识的画「-」
}

// 文字占几列（字间空一列）
static int dm_cols(const char *t)
{
    int n = 0;
    for (const char *p = t; *p; p++) n += GLYPHS[glyph_at(*p)].w + (p[1] ? 1 : 0);
    return n;
}

static void dm_layout(lv_obj_t *o)
{
    dm_t *m = lv_obj_get_user_data(o);
    int w = (dm_cols(m->t) - 1) * m->pitch + m->d, h = 6 * m->pitch + m->d;
    lv_obj_set_size(o, w, h);
    lv_obj_set_pos(o, m->cx - w / 2, m->cy - h / 2);
    lv_obj_invalidate(o);
}

static void dm_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_layer_t *L = lv_event_get_layer(e);
    dm_t *m = lv_obj_get_user_data(o);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    rd.bg_color = lv_color_hex(C_DOT);
    rd.radius = LV_RADIUS_CIRCLE;
    int col = 0;
    for (const char *p = m->t; *p; p++) {
        int g = glyph_at(*p), w = GLYPHS[g].w;
        for (int r = 0; r < 7; r++)
            for (int c = 0; c < w; c++) {
                if (!(GLYPHS[g].row[r] >> (w - 1 - c) & 1)) continue;
                lv_area_t d;
                d.x1 = a.x1 + (col + c) * m->pitch;
                d.y1 = a.y1 + r * m->pitch;
                d.x2 = d.x1 + m->d - 1;
                d.y2 = d.y1 + m->d - 1;
                lv_draw_rect(L, &rd, &d);
            }
        col += w + 1;
    }
}

static lv_obj_t *dm_create(lv_obj_t *p, dm_t *m, int pitch, int d, int cx, int cy, const char *t)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    m->pitch = pitch;
    m->d = d;
    m->cx = cx;
    m->cy = cy;
    snprintf(m->t, sizeof m->t, "%.7s", t);
    lv_obj_set_user_data(o, m);
    lv_obj_add_event_cb(o, dm_draw, LV_EVENT_DRAW_MAIN, NULL);
    dm_layout(o);
    return o;
}

static void dm_set(lv_obj_t *o, const char *t, int cx, int cy)
{
    dm_t *m = lv_obj_get_user_data(o);
    if (!strcmp(m->t, t) && m->cx == cx && m->cy == cy) return;
    snprintf(m->t, sizeof m->t, "%.7s", t);
    m->cx = cx;
    m->cy = cy;
    dm_layout(o);
}

static lv_obj_t *round_dot(lv_obj_t *p, int d)
{
    return uk_box(p, d, d, LV_RADIUS_CIRCLE, C_DOT, 0, LV_ALIGN_TOP_LEFT, 0, 0);
}

static void create(lv_obj_t *p)
{
    s_hdg = -2;
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);

    // 红外圈（带一圈暗红内光），圆心偏左下
    lv_obj_t *glow = uk_arc(p, 227, 6, 0, 360, C_GLOW, C_GLOW);
    lv_obj_t *ring = uk_arc(p, 231, 5, 0, 360, C_RED, C_RED);
    lv_obj_align(glow, LV_ALIGN_CENTER, -5, 4);
    lv_obj_align(ring, LV_ALIGN_CENTER, -5, 4);

    for (int i = 0; i < RING_N; i++) s_ring[i] = round_dot(p, i == 0 ? NORTH_D : RING_D);

    static const char *const card[4] = {"N", "E", "S", "W"};
    for (int i = 0; i < 4; i++) s_card[i] = dm_create(p, &s_dm_card[i], SMALL_PITCH, SMALL_D, UK_C, UK_C, card[i]);
    s_big = dm_create(p, &s_dm_big, BIG_PITCH, BIG_D, UK_C, BIG_Y, "--");
    s_deg = dm_create(p, &s_dm_deg, SMALL_PITCH, SMALL_D, UK_C, DEG_Y, "--o");
}

static void update(const ride_state_t *s)
{
    int hdg = s->pos_ok ? ((s->pos_hdg % 360) + 360) % 360 : -1;
    if (hdg == s_hdg) return;
    s_hdg = hdg;

    // 刻度圈和字母跟着航向转：北在屏幕上的角度 = 270° - 航向（LVGL 角度，0° 在 3 点钟，顺时针）
    float north = 270.0f - (hdg < 0 ? 0 : hdg);
    for (int i = 0; i < RING_N; i++) {
        float a = (north + i * 360.0f / RING_N) * 3.14159265f / 180.0f;
        int d = i == 0 ? NORTH_D : RING_D;
        lv_obj_set_pos(s_ring[i], (int)lroundf(UK_C + RING_R * cosf(a) - d / 2.0f),
                       (int)lroundf(UK_C + RING_R * sinf(a) - d / 2.0f));
    }
    static const char *const card[4] = {"N", "E", "S", "W"};
    for (int i = 0; i < 4; i++) {
        float a = (north + i * 90.0f) * 3.14159265f / 180.0f;
        dm_set(s_card[i], card[i], UK_C + (int)lroundf(CARD_R * cosf(a)), UK_C + (int)lroundf(CARD_R * sinf(a)));
    }

    if (hdg < 0) {
        dm_set(s_big, "--", UK_C, BIG_Y);
        dm_set(s_deg, "--o", UK_C, DEG_Y);
        return;
    }
    static const char *const dir8[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    char t[16];
    snprintf(t, sizeof t, "%do", hdg);
    dm_set(s_big, dir8[((hdg * 2 + 45) / 90) % 8], UK_C, BIG_Y);
    dm_set(s_deg, t, UK_C, DEG_Y);
}

const dial_t dial_car_compass = {"compass", create, update, NULL, NULL, DIAL_MAIN};
