// 汽车 · G 值准星。两套样式，点一下屏幕切换：
//   0 = 准星：两圈同心圆加十字，红点随 G 值移动，四个方向各一个读数；
//   1 = 小圆：中间一个带青边的圆，里面是 G 值和单位，底部「加速度」。
// G 值来自 ride_state（has_g、g_lat、g_lon）。样式 0：红点按 G 值偏移，外圈 = 1 g、内圈 = 0.5 g，超出停在外圈；
// 四个读数是各方向的分量（上 = 加速、下 = 刹车、左右 = 横向），反方向为 0。样式 1：中间显示合成 G 值。
// 没数据（has_g = false）时读数显示「--」，红点停在圆心。
#include <math.h>
#include "uk.h"
#include "app.h"

#ifndef CAR_GTARGET_PAL
#define CAR_GTARGET_PAL 0
#endif

#define C_BG     0x0C0A0E
#define C_CYAN0  0x5AC8D8   // 样式 0 外圈青色细环
#define C_RING   0xC3B4BA   // 准星圆圈
#define C_CROSS  0x7D767E   // 十字线
#define C_DOT    0xFF6AA8   // 红点（偏粉）
#define C_TXT    0xF0E6EE
#define C_CYAN1  0x70F0EC   // 样式 1 外圈
#define C_GREY1  0x373A40   // 样式 1 细灰圈
#define C_DISC   0x625268   // 样式 1 中间圆底
#define C_DISCR  0x64F0DC   // 样式 1 中间圆的青边

enum { RING_OUT = 129, RING_IN = 65, CROSS_R = 92, LABEL_R = 156, DOT_R = 10 };
#define G_FULL 1.0f   // 外圈对应的 G 值

static int s_pal = CAR_GTARGET_PAL;
static lv_obj_t *s_root, *s_dot, *s_val[4];
static DIAL_BSS ride_state_t s_last;

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, t);
    return l;
}

// 等比缩放只许 90%–110%
static void scale_text(lv_obj_t *l, int scale)
{
    lv_obj_set_style_transform_pivot_x(l, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(l, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(l, LV_CLAMP(231, scale, 281), 0);
}

static lv_obj_t *ring(lv_obj_t *p, int r, int w, int start, int sweep, uint32_t c)
{
    lv_obj_t *a = uk_arc(p, r, w, start, sweep, c, c);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_INDICATOR);
    return a;
}

static void build_target(lv_obj_t *p)
{
    ring(p, UK_C, 7, 0, 360, C_CYAN0);
    ring(p, RING_OUT + 1, 3, 0, 360, C_RING);
    ring(p, RING_IN + 1, 3, 0, 360, C_RING);
    uk_box(p, 2 * CROSS_R, 3, 0, C_CROSS, 0, LV_ALIGN_CENTER, 0, 0);
    uk_box(p, 3, 2 * CROSS_R, 0, C_CROSS, 0, LV_ALIGN_CENTER, 0, 0);

    // 红点带一圈柔光
    s_dot = uk_dot(p, DOT_R, C_DOT, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_shadow_width(s_dot, 14, 0);
    lv_obj_set_style_shadow_spread(s_dot, 1, 0);
    lv_obj_set_style_shadow_color(s_dot, lv_color_hex(C_DOT), 0);
    lv_obj_set_style_shadow_opa(s_dot, LV_OPA_70, 0);

    // 四个方向的读数：上、右、下、左
    static const int dx[4] = {0, 1, 0, -1}, dy[4] = {-1, 0, 1, 0};
    for (int i = 0; i < 4; i++)
        s_val[i] = text_at(p, &font_cnb_24, C_TXT, UK_C + dx[i] * LABEL_R, UK_C + dy[i] * LABEL_R, "--");
}

static void build_disc(lv_obj_t *p)
{
    ring(p, UK_C, 9, 0, 360, C_CYAN1);
    // 细灰圈在底部给「加速度」让出 72°–113°
    ring(p, 161, 3, 113, 319, C_GREY1);
    uk_dot(p, 66, C_DISC, LV_ALIGN_CENTER, 0, 0);
    ring(p, 70, 7, 0, 360, C_DISCR);
    s_dot = NULL;
    s_val[0] = text_at(p, &font_ox6_36, C_TXT, UK_C, 230, "--");
    for (int i = 1; i < 4; i++) s_val[i] = NULL;
    scale_text(text_at(p, &font_rjb_28, C_TXT, UK_C, 266, "G"), 230);
    text_at(p, &font_cnb_20, C_TXT, 228, 389, "加速度");
}

static void build(lv_obj_t *p)
{
    s_root = p;
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    if (s_pal == 0) build_target(p);
    else build_disc(p);
}

static void update(const ride_state_t *s)
{
    s_last = *s;
    if (!s->has_g) {   // 没有 G 值：读数「--」，红点停在圆心
        for (int i = 0; i < 4; i++)
            if (s_val[i]) uk_text(s_val[i], "--");
        if (s_dot) lv_obj_align(s_dot, LV_ALIGN_CENTER, 0, 0);
        return;
    }
    if (!s_dot) {   // 样式 1：合成 G 值
        uk_text(s_val[0], "%.2f", sqrtf(s->g_lat * s->g_lat + s->g_lon * s->g_lon));
        return;
    }
    // 上、右、下、左各方向的分量
    const float v[4] = {s->g_lon, s->g_lat, -s->g_lon, -s->g_lat};
    for (int i = 0; i < 4; i++) uk_text(s_val[i], "%.2f", v[i] > 0 ? v[i] : 0.0f);
    // 红点：加速往上、右转往右，满量程 G_FULL 到外圈，超出停在外圈
    float x = s->g_lat / G_FULL * RING_OUT, y = -s->g_lon / G_FULL * RING_OUT;
    float r = sqrtf(x * x + y * y);
    if (r > RING_OUT) {
        x *= RING_OUT / r;
        y *= RING_OUT / r;
    }
    lv_obj_align(s_dot, LV_ALIGN_CENTER, (int)lroundf(x), (int)lroundf(y));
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

const dial_t dial_car_gtarget = {"gtarget", create, update, NULL, tap, DIAL_MAIN, &s_pal, 2};
