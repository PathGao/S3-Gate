// 汽车 · G 力同心虚线
// 三圈点线同心圆，中间红点随 G 值移动；左上青色 Speed 弧、右下黄色 power 弧；上下左右四个读数。
// 读数分工（按位置定）：上 = 车速（挨着 Speed 弧末端），下 = 功率（挨着 power 弧起点），
// 左右 = 横向 G 值（左读数 = 向左的分量，右读数 = 向右的分量，反方向为 0）。红点按 G 值偏移（加速往上、右转往右），
// 外圈点线 = 1 g，超出停在外圈。没有 G 值（has_g = false）时左右「--」、红点停圆心。
// 下读数和 power 弧：电车读 has_ev_kw / ev_kw（kW，负数 = 回收；要车厂私有 PID，现在没有来源），
// 油车用发动机负荷 load_pct 近似（同 car_dualscale 橙针，读数带「%」，不是功率）；都没有时读数「--」、弧空。
// Speed 弧按车速 0–200 km/h 填，没有车速是空槽。两段弧都从左端顺时针填，暗色底槽常在。
// 不画品牌字。
#include <math.h>
#include "uk.h"
#include "app.h"

#define C_BG     0x000000
#define C_DOT0   0xF2EEE6   // 外圈点
#define C_DOT1   0xE8E4DC   // 中圈点
#define C_DOT2   0xC8C4BC   // 内圈点（暗一些）
#define C_CYAN   0x14F4FC
#define C_YELLOW 0xD8C024
#define C_TXT    0xF4F4F4
#define C_RED    0xD0103C
#define C_CYAN_OFF   0x0A3436   // 弧的空槽
#define C_YELLOW_OFF 0x332D0A

enum { SPEED_MAX = 200, KW_MAX = 150, ARC_R = 208, ARC_W = 10, LBL_V = 188, LBL_H = 197, DOT_R = 13, RING_OUT = 161 };
#define G_FULL 1.0f   // 外圈点线对应的 G 值

static lv_obj_t *s_dot, *s_val[4];   // 上、右、下、左
static lv_obj_t *s_spd_arc, *s_pwr_arc;
static int s_kind;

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

// 沿圆周的字：中心在 (r, ang)，旋转 rot 度（顺时针为正）
static lv_obj_t *arc_text(lv_obj_t *p, const lv_font_t *f, int r, float ang, float rot, const char *t)
{
    float a = ang * 3.14159265f / 180.0f;
    lv_obj_t *l = text_at(p, f, C_TXT, UK_C + (int)lroundf(r * cosf(a)), UK_C + (int)lroundf(r * sinf(a)), t);
    lv_obj_set_style_transform_pivot_x(l, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(l, lv_pct(50), 0);
    lv_obj_set_style_transform_rotation(l, (int)lroundf(rot * 10), 0);
    return l;
}

// 一圈 72 个点，从 2.5° 起每 5° 一个（正上方落在两点中间）
static void dot_ring(lv_obj_t *p, int r, int d, uint32_t c)
{
    for (int i = 0; i < 72; i++) {
        float a = (2.5f + i * 5) * 3.14159265f / 180.0f;
        int x = (int)lroundf(UK_C + r * cosf(a) - d / 2.0f);
        int y = (int)lroundf(UK_C + r * sinf(a) - d / 2.0f);
        uk_box(p, d, d, LV_RADIUS_CIRCLE, c, 0, LV_ALIGN_TOP_LEFT, x, y);
    }
}

static lv_obj_t *bar(lv_obj_t *p, int start, int sweep, uint32_t off, uint32_t c)
{
    lv_obj_t *a = uk_arc(p, ARC_R, ARC_W, start, sweep, off, c);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_INDICATOR);
    return a;
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);

    dot_ring(p, 161, 4, C_DOT0);
    dot_ring(p, 115, 3, C_DOT1);
    dot_ring(p, 70, 2, C_DOT2);

    s_spd_arc = bar(p, 197, 54, C_CYAN_OFF, C_CYAN);
    s_pwr_arc = bar(p, 18, 54, C_YELLOW_OFF, C_YELLOW);
    s_kind = CAR_KIND_NONE;

    arc_text(p, &font_mb_20, 181, 205.5f, -64.5f, "Speed");
    arc_text(p, &font_mb_20, 182, 65.0f, -25.0f, "power");
    scale_text(arc_text(p, &font_cnb_32, 196, 150.5f, 60.5f, "G-Force"), 236);
    arc_text(p, &font_cnb_20, 200, 122.5f, 32.5f, "Unit/G");

    // 四个读数
    static const int dx[4] = {0, LBL_H, 0, -LBL_H}, dy[4] = {-LBL_V, 0, LBL_V, 0};
    for (int i = 0; i < 4; i++)
        s_val[i] = text_at(p, &font_cnb_32, C_TXT, UK_C + dx[i], UK_C + dy[i], "--");

    // 红点：白芯带一圈红光
    s_dot = uk_dot(p, DOT_R, 0xFFF4F8, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_shadow_width(s_dot, 10, 0);
    lv_obj_set_style_shadow_spread(s_dot, 3, 0);
    lv_obj_set_style_shadow_color(s_dot, lv_color_hex(C_RED), 0);
    lv_obj_set_style_shadow_opa(s_dot, LV_OPA_70, 0);
}

static void update(const ride_state_t *s)
{
    bool spd = uk_speed_ok(s);
    uk_text(s_val[0], spd ? "%d" : "--", uk_speed(s));
    uk_arc_set(s_spd_arc, spd ? LV_CLAMP(0, uk_speed(s), SPEED_MAX) * 1000 / SPEED_MAX : 0);
    s_kind = ride_car_kind(s, s_kind);
    int pwr = 0;   // power 弧 0..1000
    if (s_kind == CAR_KIND_EV && s->has_ev_kw) {
        uk_text(s_val[2], "%d", (int)lroundf(s->ev_kw));
        pwr = (int)lroundf(LV_CLAMP(0, s->ev_kw, KW_MAX) * 1000 / KW_MAX);   // 回收停在 0
    } else if (s_kind != CAR_KIND_EV && s->obd_connected && s->has_load) {
        uk_text(s_val[2], "%d%%", s->load_pct);
        pwr = LV_CLAMP(0, s->load_pct, 100) * 10;
    } else {
        uk_text(s_val[2], "--");
    }
    uk_arc_set(s_pwr_arc, pwr);
    if (!s->has_g) {
        uk_text(s_val[1], "--");
        uk_text(s_val[3], "--");
        lv_obj_align(s_dot, LV_ALIGN_CENTER, 0, 0);
        return;
    }
    // 一位小数：两位小数（「0.30」）在 32 号字下会顶到圆屏左右边
    uk_text(s_val[1], "%.1f", s->g_lat > 0 ? s->g_lat : 0.0f);
    uk_text(s_val[3], "%.1f", s->g_lat < 0 ? -s->g_lat : 0.0f);
    float x = s->g_lat / G_FULL * RING_OUT, y = -s->g_lon / G_FULL * RING_OUT;
    float r = sqrtf(x * x + y * y);
    if (r > RING_OUT) {
        x *= RING_OUT / r;
        y *= RING_OUT / r;
    }
    lv_obj_align(s_dot, LV_ALIGN_CENTER, (int)lroundf(x), (int)lroundf(y));
}

const dial_t dial_car_gforce = {"gforce", create, update, NULL};
