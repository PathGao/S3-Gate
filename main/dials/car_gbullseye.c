// 汽车 · 蓝色 G 值靶心
// 上半是带刻度的白弧围起来的蓝色同心靶，红球随横向 G 值左右移动；下半是 G 值、车速、档位和电压。
// G 值来自 ride_state：读数是合成 G 值，红球按横向 G 值左右移动，位置照靶上刻度（浅圈边 0.2、中圈边 0.3、
// 深圈边 0.4 g，分段线性），超过 0.4 g 停在深圈边。没数据（has_g = false）时 G 值显示「--」，红球停在靶心。
// 档位在「N」的位置，没有数据显示「--」。右下那段细橙弧是静态装饰。
#include <math.h>
#include "uk.h"
#include "app.h"

#define C_BG      0x0D1B2B   // 下半面板和白弧外侧
#define C_NAVY    0x0F2470   // 白弧里靶子外面的底
#define C_RING0   0x0E2EDC   // 最外圈（深蓝）
#define C_RING1   0x1C6EFF
#define C_RING2   0x55B4FF
#define C_RING2I  0x80C4FF   // 浅圈靠里的一层亮光
#define C_WHITE   0xF6F8FA
#define C_TICK    0x8C8C94
#define C_TICKM   0x404048
#define C_RED     0xE41F34
#define C_GOLD    0xF2D274
#define C_GOLDE   0x5A4420   // 金字描边
#define C_ORANGE  0xFA8A2A
#define C_BLUE    0x1C92EC
#define C_SEP     0x2C3646
#define C_PILL    0x152231
#define C_PILLB   0x2C3A4A
#define C_GREEN   0x38E070

enum {
    TX = 231, TY = 181,         // 靶心
    ARC_R = 229, ARC_W = 15,    // 白弧外沿半径、宽
    LINE_Y = 318,               // 白弧下端的水平白线（上沿）
    BALL_R = 22, HALO_R = 35,
};

static lv_obj_t *s_ball, *s_g, *s_speed, *s_gear, *s_volt, *s_batt;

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

static lv_obj_t *disc(lv_obj_t *p, int cx, int cy, int r, uint32_t c)
{
    return uk_dot(p, r, c, LV_ALIGN_TOP_LEFT, cx - r, cy - r);
}

// 实心三角，尖朝 dir：0 下、1 左、2 右。(x, y) 是尖
static void tri(lv_obj_t *p, int x, int y, int dir)
{
    const int a = 7, b = 13;   // 半宽、高
    // 用逐行变短的横线填出三角
    for (int i = 0; i <= b; i++) {
        int half = a * i / b;
        if (dir == 0) uk_box(p, 2 * half + 1, 1, 0, C_RED, 0, LV_ALIGN_TOP_LEFT, x - half, y - i);
        else if (dir == 1) uk_box(p, 1, 2 * half + 1, 0, C_RED, 0, LV_ALIGN_TOP_LEFT, x + i, y - half);
        else uk_box(p, 1, 2 * half + 1, 0, C_RED, 0, LV_ALIGN_TOP_LEFT, x - i, y - half);
    }
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);

    // 白弧里面的深蓝底，再叠三层同心圆
    disc(p, UK_C, UK_C, ARC_R - ARC_W + 1, C_NAVY);
    disc(p, TX, TY, 153, C_RING0);
    disc(p, TX, TY, 110, C_RING1);
    disc(p, TX, TY, 70, C_RING2);
    // 浅圈往里渐亮：几层半透明圆叠出来
    for (int r = 64; r >= 40; r -= 6) {
        lv_obj_t *g = disc(p, TX, TY, r, C_RING2I);
        lv_obj_set_style_bg_opa(g, 40, 0);
    }

    // 淡十字线
    lv_obj_t *h = uk_box(p, 340, 1, 0, 0x7FA0E0, 0, LV_ALIGN_TOP_LEFT, TX - 170, TY);
    lv_obj_set_style_bg_opa(h, LV_OPA_40, 0);
    lv_obj_t *v = uk_box(p, 1, LINE_Y - 30, 0, 0x7FA0E0, 0, LV_ALIGN_TOP_LEFT, TX, 30);
    lv_obj_set_style_bg_opa(v, LV_OPA_40, 0);

    // 白线以下盖回面板色，把同心圆截平
    uk_box(p, UK_W, UK_W - LINE_Y, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, LINE_Y);

    // 白弧：两端落在水平白线上，带 6° 一格的刻度、30° 一根长刻度
    int dy = LINE_Y + 2 - UK_C;
    int end = (int)lroundf(asinf((float)dy / (ARC_R - ARC_W / 2)) * 180.0f / 3.14159265f);
    lv_obj_t *arc = uk_arc(p, ARC_R, ARC_W, 180 - end, 180 + 2 * end, C_WHITE, C_WHITE);
    lv_obj_set_style_arc_rounded(arc, false, LV_PART_MAIN);
    int hw = (int)lroundf(sqrtf((float)(ARC_R * ARC_R - dy * dy)));
    uk_box(p, 2 * hw, 4, 0, C_WHITE, 0, LV_ALIGN_TOP_LEFT, UK_C - hw, LINE_Y);
    uk_ticks(p, ARC_R - ARC_W + 6, 162, 216, 36, 5, 5, 5, 1, 1, C_TICK, C_TICK, -1, 0);
    // 长刻度：270° 那根被顶上的红三角盖住，不画
    uk_ticks(p, ARC_R - ARC_W + 10, 180, 60, 2, 1, 10, 10, 2, 2, C_TICKM, C_TICKM, -1, 0);
    uk_ticks(p, ARC_R - ARC_W + 10, 300, 60, 2, 1, 10, 10, 2, 2, C_TICKM, C_TICKM, -1, 0);

    tri(p, UK_C, 23, 0);
    tri(p, 30, TY, 1);
    tri(p, 436, TY, 2);
    text_at(p, &font_cnb_24, C_WHITE, 61, TY + 1, "左");
    text_at(p, &font_cnb_24, C_WHITE, 401, TY - 1, "右");

    // 靶上的 G 刻度
    static const char *const gl[] = {"0.4", "0.3", "0.2"};
    static const int gy[] = {44, 88, 128};
    // 金色字带一圈深棕描边：四份 ±1 px 的深色字垫底
    static const int ox[] = {-1, 1, 0, 0}, oy[] = {0, 0, -1, 1};
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < 4; k++)
            scale_text(text_at(p, &font_mxb_20, C_GOLDE, TX - 2 + ox[k], gy[i] + oy[k], gl[i]), 236);
        scale_text(text_at(p, &font_mxb_20, C_GOLD, TX - 2, gy[i], gl[i]), 236);
    }

    // 红球：白圈 + 上橙下红的球 + 左上高光
    s_ball = uk_dot(p, HALO_R, C_WHITE, LV_ALIGN_TOP_LEFT, TX - HALO_R, TY - HALO_R);
    lv_obj_t *ball = uk_dot(s_ball, BALL_R, 0xFF9A28, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_grad_color(ball, lv_color_hex(0xF01A0C), 0);
    lv_obj_set_style_bg_grad_dir(ball, LV_GRAD_DIR_VER, 0);
    lv_obj_t *hl = uk_dot(s_ball, 6, 0xFFF4E8, LV_ALIGN_CENTER, -7, -10);
    lv_obj_set_style_bg_opa(hl, LV_OPA_80, 0);

    // 右下细橙弧（静态）
    lv_obj_t *oa = uk_arc(p, 226, 3, 22, 17, C_ORANGE, C_ORANGE);
    lv_obj_set_style_arc_rounded(oa, true, LV_PART_MAIN);

    // 下半：G 值 | 车速
    s_g = uk_label(p, &font_mb_44, C_ORANGE, LV_ALIGN_TOP_RIGHT, -(UK_W - 183), 336);
    lv_label_set_text(s_g, "--");
    text_at(p, &font_mb_20, C_ORANGE, 193, 368, "G");
    uk_box(p, 2, 55, 0, C_SEP, 0, LV_ALIGN_TOP_LEFT, 214, 330);
    s_speed = uk_label(p, &font_mb_70, C_WHITE, LV_ALIGN_TOP_RIGHT, -(UK_W - 325), 331);
    lv_label_set_text(s_speed, "--");
    s_gear = uk_label(p, &font_mb_28, C_BLUE, LV_ALIGN_TOP_LEFT, 330, 327);
    lv_label_set_text(s_gear, "--");
    text_at(p, &font_mxb_16, C_WHITE, 351, 376, "KM/H");

    // 底部药丸：绿点 实时 | 电池 电压。药丸和整组墨迹（电压按「13.4V」）都以 x=233 居中，各项中线都在 y=415
    lv_obj_t *pill = uk_box(p, 214, 38, 19, C_PILL, C_PILLB, LV_ALIGN_TOP_LEFT, 126, 396);
    lv_obj_set_style_border_width(pill, 1, 0);
    uk_dot(p, 4, C_GREEN, LV_ALIGN_TOP_LEFT, 150, 411);
    scale_text(text_at(p, &font_cnb_16, C_WHITE, 196, 416, "实时"), 282);
    uk_box(p, 1, 14, 0, C_PILLB, 0, LV_ALIGN_TOP_LEFT, 237, 408);
    // 汽车蓄电池（公共画法）：顶上两根极柱，电量按电瓶电压
    s_batt = uk_batt(p, UK_BATT_LINE | UK_BATT_POSTS, 17, 14, C_GREEN, UK_BATT_NO_DIM);
    lv_obj_align(s_batt, LV_ALIGN_TOP_LEFT, 246, 408);
    s_volt = uk_label(p, &font_rcbk_20, C_WHITE, LV_ALIGN_TOP_LEFT, 269, 408);
    lv_label_set_text(s_volt, "--");
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    // 电压按 has_batt_v：车不回电压时「--」、电池空壳
    bool has_bv = s->obd_connected && s->has_batt_v;
    uk_batt_set(s_batt, uk_batt_pct_12v(has_bv, s->batt_v));
#ifdef GB_TEST
    uk_text(s_g, "1.88");
#else
    if (s->has_g) uk_text(s_g, "%.2f", sqrtf(s->g_lat * s->g_lat + s->g_lon * s->g_lon));
    else uk_text(s_g, "--");
#endif
    // 红球：横向 G 值 → 离靶心的距离，按三圈半径 70 / 110 / 153 对 0.2 / 0.3 / 0.4 g 分段线性；没数据停靶心
    float g = s->has_g ? fabsf(s->g_lat) : 0;
    float d = g <= 0.2f ? g / 0.2f * 70 : g <= 0.3f ? 70 + (g - 0.2f) / 0.1f * 40 : 110 + LV_MIN(g - 0.3f, 0.1f) / 0.1f * 43;
    int dx = (int)lroundf(s->g_lat < 0 ? -d : d);
    lv_obj_set_pos(s_ball, TX - HALO_R + dx, TY - HALO_R);

    bool ok = uk_speed_ok(s);
    int v = uk_speed(s);
    // 三位数用窄一号的字，免得压到分隔线
    lv_obj_set_style_text_font(s_speed, ok && v >= 100 ? &font_mb_56 : &font_mb_70, 0);
    lv_obj_align(s_speed, LV_ALIGN_TOP_RIGHT, -(UK_W - 325), ok && v >= 100 ? 342 : 331);
    uk_text(s_speed, ok ? "%d" : "--", v);
    if (has_bv) uk_text(s_volt, "%.1fV", s->batt_v);
    else uk_text(s_volt, "--");
}

const dial_t dial_car_gbullseye = {"gbullseye", create, update, NULL};
