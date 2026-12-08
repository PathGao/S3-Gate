// 汽车 · 领航员方向盘：黑底，中间细灰圆圈，七段数码管车速。
// 赛车方向盘插画需要底图，先不做。
// 七段数码不是字体：每段是两端 45° 尖头的六边形，相邻段尖头相接，外角自然成切角、中腰两侧成 V 口。
// 段在画布上逐像素算（4×4 超采样抗锯齿），只在车速变了时重画。
// 每一位数码在画布上的位置只有 6 种（1 位 1 种、2 位 2 种、3 位 3 种），每种位置把 7 段各自盖住哪些取样点
// 第一次用到时算好留着（每个像素 16 个取样点一个 16 位掩码），之后换数字只做按位或和数 1 的个数，
// 画面和逐点判断逐位相同（D5，2026-12-08）。掩码区一次分 44 KB，放 PSRAM，进过以后一直留着。
#include <math.h>
#include <string.h>
#include "uk.h"
#include "app.h"

#define C_BG    0x000000
#define C_RING  0x48474D
#define C_SEG   0xBCB9C0

enum {
    RING_R = 115, RING_W = 2,
    DIG_W = 61, DIG_H = 83, SEG_T = 9, DIG_GAP = 18,    // 一位数码 61×83，笔画 9
    MAX_DIG = 3,
    CV_W = MAX_DIG * DIG_W + (MAX_DIG - 1) * DIG_GAP + 4, CV_H = DIG_H + 4,
    CV_X = UK_C - CV_W / 2, CV_Y = UK_C + 2 - CV_H / 2,   // 数码比圆心低 2 px
};

static lv_obj_t *s_cv;
static lv_draw_buf_t *s_buf;
static char s_shown[12];

// 段编号：0 上、1 右上、2 右下、3 下、4 左下、5 左上、6 中
static const uint8_t DIGIT_SEGS[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};

// 一位数码的尺寸（三位数时整体缩到 90%，不然右上角碰到圆圈）
typedef struct { float w, h, t; } dig_t;

// 点 (x, y) 在不在一段里：段是水平或竖直中线 (ax,ay)→(bx,by) 上的六边形，半宽 hw，两端 45° 尖头
static bool in_seg(float x, float y, float ax, float ay, float bx, float by, float hw)
{
    float u, v, len;
    if (ay == by) { u = x - ax; v = fabsf(y - ay); len = bx - ax; }
    else { u = y - ay; v = fabsf(x - ax); len = by - ay; }
    return v <= hw && v <= u && v <= len - u;
}

// 7 段的中线（数码自己的坐标）
static void seg_lines(const dig_t *d, float L[7][4])
{
    const float h = d->t / 2.0f;
    const float l = h, r = d->w - h, t = h, m = d->h / 2.0f, b = d->h - h;
    const float V[7][4] = {
        {l, t, r, t}, {r, t, r, m}, {r, m, r, b}, {l, b, r, b}, {l, m, l, b}, {l, t, l, m}, {l, m, r, m},
    };
    memcpy(L, V, sizeof V);
}

// 一种位置上一段盖住的取样点：画布像素 [x0, x0+w) × [y0, y0+h)，每像素 16 位，第 sy*4+sx 位 = 那个取样点在段里
typedef struct {
    int16_t x0, y0, w, h;
    uint16_t *m;
} segmask_t;
typedef struct {
    bool ok;
    segmask_t s[7];
} slot_t;
#define SLOTS 6
static DIAL_BSS slot_t s_slot[SLOTS];   // n 位数里的第 i 位 → 第 n(n-1)/2 + i 个
static uint16_t *s_arena;               // 所有掩码放一块（大块 malloc 落在 PSRAM），不释放
static size_t s_arena_used, s_arena_cap;

// 算一种位置的 7 段掩码。框按段的中线外扩 1 像素取（比半宽多出余量），框外的取样点一定不在段里
static bool make_slot(slot_t *S, const dig_t *d, float ox, float y0)
{
    float L[7][4];
    seg_lines(d, L);
    const float hw = d->t / 2.0f;
    int bx0 = (int)ox, bx1 = (int)(ox + d->w) + 1, by0 = (int)y0, by1 = (int)(y0 + d->h) + 1;   // 数码的框（和逐点画时一样）
    if (bx1 > CV_W) bx1 = CV_W;
    if (by1 > CV_H) by1 = CV_H;
    for (int j = 0; j < 7; j++) {
        float lx = L[j][0], ly = L[j][1], rx = L[j][2], ry = L[j][3];
        float ex = ly == ry ? 0 : hw, ey = ly == ry ? hw : 0;   // 水平段上下有半宽，竖直段左右有半宽
        int x0 = (int)floorf(ox + lx - ex) - 1, x1 = (int)ceilf(ox + rx + ex) + 2;
        int y0i = (int)floorf(y0 + ly - ey) - 1, y1 = (int)ceilf(y0 + ry + ey) + 2;
        if (x0 < bx0) x0 = bx0;
        if (y0i < by0) y0i = by0;
        if (x1 > bx1) x1 = bx1;
        if (y1 > by1) y1 = by1;
        segmask_t *M = &S->s[j];
        M->x0 = x0;
        M->y0 = y0i;
        M->w = x1 > x0 ? x1 - x0 : 0;
        M->h = y1 > y0i ? y1 - y0i : 0;
        size_t need = (size_t)M->w * M->h;
        if (s_arena_used + need > s_arena_cap) return false;
        M->m = s_arena + s_arena_used;
        s_arena_used += need;
        for (int y = M->y0; y < M->y0 + M->h; y++)
            for (int x = M->x0; x < M->x0 + M->w; x++) {
                uint16_t bits = 0;
                for (int sy = 0; sy < 4; sy++)
                    for (int sx = 0; sx < 4; sx++)
                        if (in_seg(x + (sx + 0.5f) / 4 - ox, y + (sy + 0.5f) / 4 - y0, L[j][0], L[j][1], L[j][2], L[j][3], hw))
                            bits |= 1u << (sy * 4 + sx);
                M->m[(y - M->y0) * M->w + (x - M->x0)] = bits;
            }
    }
    S->ok = true;
    return true;
}

static void paint(const char *txt)
{
    lv_canvas_fill_bg(s_cv, lv_color_hex(C_BG), LV_OPA_COVER);
    int n = (int)strlen(txt);
    float k = n >= 3 ? 0.9f : 1.0f;
    dig_t d = {DIG_W * k, DIG_H * k, SEG_T * k};
    float gap = DIG_GAP * k, w = n * d.w + (n - 1) * gap;
    float x0 = (CV_W - w) / 2, y0 = (CV_H - d.h) / 2;
    lv_color_t bg = lv_color_hex(C_BG), fg = lv_color_hex(C_SEG);
    if (!s_arena) {
        s_arena_cap = 22 * 1024;   // 6 种位置 × 7 段，全用到 20,980 个像素（主机上数过，框只取决于常量），留点余量
        s_arena = lv_malloc(s_arena_cap * sizeof *s_arena);
        if (!s_arena) s_arena_cap = 0;
    }
    for (int i = 0; i < n && n <= 3; i++) {
        uint8_t segs = txt[i] == '-' ? 0x40 : (txt[i] >= '0' && txt[i] <= '9') ? DIGIT_SEGS[txt[i] - '0'] : 0;
        float ox = x0 + i * (d.w + gap);
        slot_t *S = &s_slot[n * (n - 1) / 2 + i];
        if (!S->ok && !make_slot(S, &d, ox, y0)) continue;   // 内存不够：这一位不画（不会发生，留个底）
        int bx1 = (int)(ox + d.w) + 1, by1 = (int)(y0 + d.h) + 1;
        for (int y = (int)y0; y < by1 && y < CV_H; y++) {
            for (int x = (int)ox; x < bx1 && x < CV_W; x++) {
                uint16_t bits = 0;
                for (int j = 0; j < 7; j++) {
                    const segmask_t *M = &S->s[j];
                    if (!(segs >> j & 1) || (unsigned)(x - M->x0) >= (unsigned)M->w || (unsigned)(y - M->y0) >= (unsigned)M->h) continue;
                    bits |= M->m[(y - M->y0) * M->w + (x - M->x0)];
                }
                int cov = __builtin_popcount(bits);
                if (cov) lv_canvas_set_px(s_cv, x, y, lv_color_mix(fg, bg, (uint8_t)(cov * 255 / 16)), LV_OPA_COVER);
            }
        }
    }
    lv_obj_invalidate(s_cv);
}

static void destroy(void)
{
    if (s_buf) lv_draw_buf_destroy(s_buf);
    s_buf = NULL;
    s_cv = NULL;
}

static void create(lv_obj_t *p)
{
    s_shown[0] = 0;
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    s_buf = lv_draw_buf_create(CV_W, CV_H, LV_COLOR_FORMAT_RGB565, 0);
    if (s_buf) {
        s_cv = lv_canvas_create(p);
        lv_obj_remove_flag(s_cv, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_canvas_set_draw_buf(s_cv, s_buf);
        lv_obj_set_pos(s_cv, CV_X, CV_Y);
    }
    // 圆圈画在画布上面（画布比圆圈内径宽）
    lv_obj_t *ring = uk_arc(p, RING_R, RING_W, 0, 360, C_RING, C_RING);
    lv_obj_set_style_arc_rounded(ring, false, LV_PART_MAIN);
    lv_obj_align(ring, LV_ALIGN_CENTER, 0, 1);   // 圆心比屏幕中心低 1 px

}

static void update(const ride_state_t *s)
{
    char t[12];
    if (uk_speed_ok(s)) snprintf(t, sizeof t, "%d", LV_CLAMP(0, uk_speed(s), 999));
    else snprintf(t, sizeof t, "--");
    if (!s_cv || strcmp(t, s_shown) == 0) return;
    memcpy(s_shown, t, sizeof s_shown);
    paint(t);
}

const dial_t dial_car_wheel = {"wheel", create, update, destroy, NULL, DIAL_MAIN};
