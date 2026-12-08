// 摩托 · 科幻 HUD：蓝紫底、橙色上下大弧、中间蓝色分段圈里斜体橙字车速（版式学 MotoNav 安卓版息屏路测视频里的表盘，代码自写）。
// 数据：车速；左小表横向 G（g_lat，右为正）、右小表纵向 G（g_lon，加速为正）；
// 左竖刻度 0–60 和「>」指针是压弯角（|lean_deg|）；右侧 POWER 分段条是本机电量；
// 顶部面板 SIGNAL…RCV 和中间的波形是固定的装饰（参考里也不动）；底部刻度尺是航向（随 pos_hdg 平移，▼ 固定在正中）；
// 两个「--.-Bar」是前后胎压，还没有胎压数据，先显示 --.-（等胎压帽硬件定了再接）。
#include <math.h>
#include <stdio.h>
#include "uk.h"
#include "app.h"

LV_FONT_DECLARE(font_orbs_60);   // Orbitron Black 斜切 10°，0-9 -：数字高 43
LV_FONT_DECLARE(font_oxs_22);    // Oxanium SemiBold 22：G 值、胎压
LV_FONT_DECLARE(font_oxs_12);    // Oxanium SemiBold 12：小标签

#define C_BG0     0x0C0E62   // 边缘
#define C_BG1     0x2226C4   // 中间
#define C_PANEL   0x9A98F4   // 顶部面板描边
#define C_PANEL_F 0x2C2FB4
#define C_ORANGE  0xFFB23C
#define C_GLOW    0xFF8A1C
#define C_BLUE    0x2E8CFF
#define C_BLUE_D  0x1A3AA8
#define C_CYAN    0x5FC8FF
#define C_TICK    0xD8D8FF
#define C_TEXT    0xE6E6FF
#define C_LABEL   0x7F9BFF
#define C_DOT     0x3446C8

enum {
    C = 233,
    ARC_TOP_R = 153, ARC_BOT_R = 149,   // 橙色大弧中心线半径
    RING_R = 66,                        // 中间蓝色分段圈
    SPEED_Y = 229,
    GL_X = 169, GR_X = 300, G_Y = 155, G_R = 30,   // 左右小表
    SC_A0 = 147, SC_A1 = 218,           // 左侧弧形刻度：0 在 147°（左下），60 在 218°（左上），LVGL 角度
    SC_RO = 182, SC_LM = 20, SC_LS = 10, SC_RL = 199, SC_RP = 219,   // 刻度外端半径、长短刻度长（水平朝里）、数字、指针
    PW_X0 = 372, PW_Y0 = 118, PW_N = 22, PW_H = 6, PW_GAP = 4,   // 电量条
    WV_X = 172, WV_Y = 52, WV_W = 124, WV_H = 26, WV_N = 62,    // 波形（固定装饰）
    TP_X = 112, TP_Y = 398, TP_W = 242, TP_H = 26,              // 航向刻度尺
    BAR_Y = 384,
};

static lv_obj_t *s_bg, *s_speed, *s_glat, *s_glon, *s_gl, *s_gr, *s_ptr, *s_pw, *s_tape, *s_tire[2];
static float s_lat, s_lon, s_lean;
static bool s_has_g, s_has_lean;
static int s_batt = -1, s_hdg;

#define RAD(d) ((d) * 3.14159265f / 180.0f)

static void arc(lv_layer_t *L, float cx, float cy, int r, int w, float a0, float a1, uint32_t c, lv_opa_t opa, bool round)
{
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = (int32_t)cx;
    d.center.y = (int32_t)cy;
    d.radius = r;
    d.width = w;
    d.start_angle = a0;
    d.end_angle = a1;
    d.color = lv_color_hex(c);
    d.opa = opa;
    d.rounded = round;
    lv_draw_arc(L, &d);
}

static void line(lv_layer_t *L, float x1, float y1, float x2, float y2, int w, uint32_t c, lv_opa_t opa)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1.x = x1; d.p1.y = y1; d.p2.x = x2; d.p2.y = y2;
    d.width = w;
    d.color = lv_color_hex(c);
    d.opa = opa;
    lv_draw_line(L, &d);
}

static void rect(lv_layer_t *L, int x, int y, int w, int h, int radius, uint32_t c, lv_opa_t opa)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(c);
    d.bg_opa = opa;
    d.radius = radius;
    lv_area_t a = {x, y, x + w - 1, y + h - 1};
    lv_draw_rect(L, &d, &a);
}

static void tri(lv_layer_t *L, float x0, float y0, float x1, float y1, float x2, float y2, uint32_t c, lv_opa_t opa)
{
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color = lv_color_hex(c);
    d.opa = opa;
    d.p[0].x = x0; d.p[0].y = y0; d.p[1].x = x1; d.p[1].y = y1; d.p[2].x = x2; d.p[2].y = y2;
    lv_draw_triangle(L, &d);
}

static void poly(lv_layer_t *L, const float (*p)[2], int n, int w, uint32_t c, lv_opa_t opa)
{
    for (int i = 0; i < n; i++) line(L, p[i][0], p[i][1], p[(i + 1) % n][0], p[(i + 1) % n][1], w, c, opa);
}

static void text(lv_layer_t *L, const lv_font_t *f, const char *t, int x, int y, int w, lv_text_align_t al, uint32_t c)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = f;
    d.color = lv_color_hex(c);
    d.align = al;
    d.text = t;
    d.text_local = 1;
    lv_area_t a = {x, y, x + w - 1, y + f->line_height};
    lv_draw_label(L, &d, &a);
}

static void wave(lv_layer_t *L);

// ---- 不动的部分：底色、面板、大弧、刻度、圈 ----
static void bg_draw(lv_event_t *e)
{
    lv_layer_t *L = lv_event_get_layer(e);
    // 底色：中间亮边缘暗，同心圆一圈圈叠
    for (int r = 233; r > 0; r -= 6) {
        float t = r / 233.0f;
        lv_color_t c = lv_color_mix(lv_color_hex(C_BG0), lv_color_hex(C_BG1), (uint8_t)(255 * t * t));
        lv_draw_arc_dsc_t d;
        lv_draw_arc_dsc_init(&d);
        d.center.x = C; d.center.y = C; d.radius = r; d.width = 7; d.start_angle = 0; d.end_angle = 360; d.color = c;
        lv_draw_arc(L, &d);
    }
    // 下面一条略亮的带子（航向尺所在）
    rect(L, 0, 380, 466, 86, 0, 0x3438D8, LV_OPA_40);

    // 顶部面板：外框六边形 + 下沿中间凸出一块
    static const float P[][2] = {{118, 42}, {348, 42}, {370, 62}, {354, 90}, {300, 90}, {290, 100}, {176, 100},
                                 {166, 90}, {112, 90}, {96, 62}};
    rect(L, 112, 44, 242, 46, 6, C_PANEL_F, LV_OPA_60);
    rect(L, 176, 88, 114, 12, 0, C_PANEL_F, LV_OPA_60);
    poly(L, P, 10, 3, C_PANEL, LV_OPA_COVER);
    static const float Q[][2] = {{126, 50}, {340, 50}, {356, 64}, {344, 82}, {122, 82}, {108, 64}};
    poly(L, Q, 6, 1, C_PANEL, LV_OPA_50);
    text(L, &font_oxs_12, "SIGNAL", 116, 70, 60, LV_TEXT_ALIGN_LEFT, C_LABEL);
    text(L, &font_oxs_12, "RCV", 310, 70, 40, LV_TEXT_ALIGN_RIGHT, C_LABEL);
    wave(L);

    // 小菱形和 POWER 标签
    tri(L, 94, 86, 101, 93, 94, 100, C_BLUE, LV_OPA_COVER);
    tri(L, 94, 86, 87, 93, 94, 100, C_BLUE, LV_OPA_COVER);
    tri(L, 378, 92, 385, 99, 378, 106, C_BLUE, LV_OPA_COVER);
    tri(L, 378, 92, 371, 99, 378, 106, C_BLUE, LV_OPA_COVER);
    text(L, &font_oxs_12, "POWER", 386, 104, 60, LV_TEXT_ALIGN_LEFT, C_LABEL);

    // 橙色大弧：先画宽的半透明当光晕
    for (int g = 3; g >= 1; g--) {   // 三层光晕，越外越淡
        arc(L, C, C, ARC_TOP_R + 4 + 4 * g, 8 + 8 * g, 202, 338, C_GLOW, (lv_opa_t)(18 + 14 * (3 - g)), true);
        arc(L, C, C, ARC_BOT_R + 5 + 4 * g, 10 + 8 * g, 18, 162, C_GLOW, (lv_opa_t)(18 + 14 * (3 - g)), true);
    }
    arc(L, C, C, ARC_TOP_R + 4, 8, 202, 338, C_ORANGE, LV_OPA_COVER, true);
    arc(L, C, C, ARC_BOT_R + 5, 10, 18, 162, C_ORANGE, LV_OPA_COVER, true);
    arc(L, C, C, ARC_TOP_R + 2, 3, 204, 336, 0xFFE2A8, LV_OPA_70, true);   // 弧心一条亮线
    arc(L, C, C, ARC_BOT_R + 2, 4, 20, 160, 0xFFE2A8, LV_OPA_70, true);
    // 上弧里面一圈点状刻度，两侧细弧
    for (int a = 236; a <= 304; a += 4) {
        float r0 = 128, r1 = a % 20 == 0 ? 136 : 132;
        line(L, C + r0 * cosf(RAD(a)), C + r0 * sinf(RAD(a)), C + r1 * cosf(RAD(a)), C + r1 * sinf(RAD(a)), 2, C_TICK,
             LV_OPA_70);
    }
    arc(L, C, C, 122, 2, 150, 212, C_TICK, LV_OPA_60, false);
    arc(L, C, C, 122, 2, 328, 390, C_TICK, LV_OPA_60, false);
    // 左右下方的点状短刻度
    for (int a = 0; a < 12; a++) {
        float al = 118 + a * 4.5f, ar = 62 - a * 4.5f;
        int len = a % 4 == 0 ? 9 : 5;
        line(L, C + 100 * cosf(RAD(al)), C + 100 * sinf(RAD(al)), C + (100 - len) * cosf(RAD(al)),
             C + (100 - len) * sinf(RAD(al)), 2, C_TICK, LV_OPA_70);
        line(L, C + 100 * cosf(RAD(ar)), C + 100 * sinf(RAD(ar)), C + (100 - len) * cosf(RAD(ar)),
             C + (100 - len) * sinf(RAD(ar)), 2, C_TICK, LV_OPA_70);
    }
    // 左右水平标线（外端小方块）
    line(L, 96, 227, 140, 227, 2, C_TICK, LV_OPA_COVER);
    rect(L, 90, 223, 8, 8, 1, C_TICK, LV_OPA_COVER);
    rect(L, 92, 225, 4, 4, 0, C_BG1, LV_OPA_COVER);
    line(L, 330, 234, 374, 234, 2, C_TICK, LV_OPA_COVER);
    rect(L, 372, 230, 8, 8, 1, C_TICK, LV_OPA_COVER);
    rect(L, 374, 232, 4, 4, 0, C_BG1, LV_OPA_COVER);

    // 中间的球：深蓝底、点阵、蓝色分段圈（6 段，带光晕）
    arc(L, C, C, RING_R - 6, RING_R - 6, 0, 360, 0x1C2490, LV_OPA_COVER, false);
    for (int y = -56; y <= 56; y += 5)
        for (int x = -56; x <= 56; x += 5) {
            float d = sqrtf((float)(x * x + y * y));
            if (d > 56) continue;
            rect(L, C + x - 1, C + y - 1, 2, 2, 0, C_DOT, (lv_opa_t)(255 - d * 3));
        }
    for (int k = 0; k < 6; k++) {
        float a0 = k * 60 + 8, a1 = k * 60 + 52;
        arc(L, C, C, RING_R + 4, 10, a0, a1, C_BLUE, LV_OPA_30, true);
        arc(L, C, C, RING_R + 1, 4, a0, a1, C_BLUE, LV_OPA_COVER, true);
    }
    // 车速下方的单位小台
    static const float T[][2] = {{212, 300}, {262, 300}, {272, 314}, {202, 314}};
    tri(L, T[0][0], T[0][1], T[1][0], T[1][1], T[2][0], T[2][1], C_BLUE, LV_OPA_COVER);
    tri(L, T[0][0], T[0][1], T[2][0], T[2][1], T[3][0], T[3][1], C_BLUE, LV_OPA_COVER);
    text(L, &font_oxs_12, "KM/H", 187, 318, 100, LV_TEXT_ALIGN_CENTER, C_BLUE);
    text(L, &font_oxs_12, "G-FORCE", 187, 120, 100, LV_TEXT_ALIGN_CENTER, C_LABEL);

    // 左侧弧形刻度 0–60（压弯角）：每 2° 一根，10° 一根长的带数字
    for (int v = 0; v <= 60; v += 2) {
        float a = RAD(SC_A0 + (SC_A1 - SC_A0) * v / 60.0f), ca = cosf(a), sa = sinf(a);
        bool major = v % 10 == 0;
        float x0 = C + SC_RO * ca, y0 = C + SC_RO * sa;   // 参考里刻度是水平短横，排在一段弧上
        line(L, x0, y0, x0 + (major ? SC_LM : SC_LS), y0, major ? 3 : 2, C_TICK, LV_OPA_COVER);
        if (major) {
            char b[4];
            snprintf(b, sizeof b, "%02d", v);
            text(L, &font_oxs_12, b, (int)(C + SC_RL * ca) - 11, (int)(C + SC_RL * sa) - 7, 22, LV_TEXT_ALIGN_CENTER,
                 C_TICK);
        }
    }

    // 两个胎压上方的小气泡
    static const int B[][3] = {{120, 368, 4}, {130, 374, 3}, {112, 376, 2}, {346, 368, 4}, {336, 374, 3}, {354, 377, 2}};
    for (int i = 0; i < 6; i++) arc(L, B[i][0], B[i][1], B[i][2], 1, 0, 360, C_TICK, LV_OPA_70, false);
    // 航向尺的 ▼
    tri(L, 226, 390, 240, 390, 233, 400, C_BLUE, LV_OPA_COVER);
}

// ---- 左右小 G 表：外圈、十字、上下箭头，点表示当前值 ----
static void gauge_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_layer_t *L = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    float cx = (a.x1 + a.x2) / 2.0f, cy = (a.y1 + a.y2) / 2.0f;
    bool lat = o == s_gl;
    float v = lat ? s_lat : s_lon;
    arc(L, cx, cy, G_R, 2, 0, 360, C_PANEL, LV_OPA_COVER, false);
    arc(L, cx, cy, G_R - 6, 1, 0, 360, C_PANEL, LV_OPA_50, false);
    for (int k = 0; k < 24; k++) {   // 外圈短刻度
        float r0 = G_R + 2, r1 = G_R + (k % 6 == 0 ? 7 : 4);
        line(L, cx + r0 * cosf(RAD(k * 15)), cy + r0 * sinf(RAD(k * 15)), cx + r1 * cosf(RAD(k * 15)),
             cy + r1 * sinf(RAD(k * 15)), 1, C_TICK, LV_OPA_70);
    }
    line(L, cx - G_R + 6, cy, cx + G_R - 6, cy, 1, C_PANEL, LV_OPA_50);
    line(L, cx, cy - G_R + 6, cx, cy + G_R - 6, 1, C_PANEL, LV_OPA_50);
    // 上下箭头（左表）或左右箭头（右表）
    if (lat) {
        tri(L, cx - 7, cy - G_R + 14, cx + 7, cy - G_R + 14, cx, cy - G_R + 6, C_CYAN, LV_OPA_COVER);
        tri(L, cx - 7, cy + G_R - 14, cx + 7, cy + G_R - 14, cx, cy + G_R - 6, C_CYAN, LV_OPA_COVER);
    }
    // 右表：已用 G 的扇形（0–1.5 g 对应 0–270°）
    else if (s_has_g) {
        float sweep = fminf(fabsf(v) / 1.5f, 1) * 270;
        if (sweep > 2) arc(L, cx, cy, G_R - 8, 10, 135, 135 + sweep, C_LABEL, LV_OPA_60, false);
    }
    if (s_has_g) {   // 当前值的小点：横向 G 左右移、纵向 G 上下移，满格 1 g
        float k = fmaxf(-1, fminf(1, v)) * (G_R - 6);
        float x = lat ? cx + k : cx, y = lat ? cy : cy - k;
        arc(L, x, y, 4, 4, 0, 360, C_ORANGE, LV_OPA_COVER, false);
    }
}

// ---- 压弯角指针「>」 ----
static void ptr_draw(lv_event_t *e)
{
    lv_layer_t *L = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    float x = a.x1, y = a.y1;
    uint32_t c = s_has_lean ? C_TEXT : C_LABEL;
    line(L, x + 2, y + 2, x + 16, y + 10, 4, c, LV_OPA_COVER);
    line(L, x + 16, y + 10, x + 2, y + 18, 4, c, LV_OPA_COVER);
}

// ---- 电量条：右侧一列横条，从下往上亮，右端贴着屏幕边 ----
static void pw_draw(lv_event_t *e)
{
    lv_layer_t *L = lv_event_get_layer(e);
    int lit = s_batt < 0 ? 0 : (s_batt * PW_N + 50) / 100;
    for (int i = 0; i < PW_N; i++) {
        int y = PW_Y0 + (PW_N - 1 - i) * (PW_H + PW_GAP);
        float dy = y + PW_H / 2.0f - C;
        int x1 = (int)(C + sqrtf(fmaxf(0, 226.0f * 226.0f - dy * dy)));   // 屏边内 7 px
        int x0 = PW_X0 + (int)(fabsf(dy) * 0.10f);
        rect(L, x0, y, x1 - x0, PW_H, 1, i < lit ? C_BLUE : C_BLUE_D, i < lit ? LV_OPA_COVER : LV_OPA_70);
    }
}

// ---- 顶部波形：固定装饰，几个正弦叠出来，中间段幅度大、两头收 ----
static void wave(lv_layer_t *L)
{
    float mid = WV_Y + WV_H / 2.0f, step = (float)WV_W / (WV_N - 1), py = mid;
    for (int i = 0; i < WV_N; i++) {
        float t = (float)i / (WV_N - 1), env = sinf(t * 3.14159265f);
        float y = mid - (WV_H / 2.0f) * env * (0.55f * sinf(i * 1.7f) + 0.3f * sinf(i * 0.63f + 1) + 0.15f * sinf(i * 3.1f));
        if (i) line(L, WV_X + (i - 1) * step, py, WV_X + i * step, y, 2, C_CYAN, LV_OPA_COVER);
        py = y;
    }
}

// ---- 航向尺：每 5° 一根，30° 一根长的，北写 N ----
static void tape_draw(lv_event_t *e)
{
    lv_layer_t *L = lv_event_get_layer(e);
    const float px_deg = 2.6f;   // 每度 2.6 像素，尺宽显示约 ±46°
    int base = TP_Y + 6;
    line(L, TP_X, base, TP_X + TP_W, base, 2, C_TICK, LV_OPA_COVER);
    for (int d = -50; d <= 50; d++) {
        int h = ((s_hdg + d) % 360 + 360) % 360;
        if (h % 5) continue;
        float x = C + d * px_deg;
        if (x < TP_X || x > TP_X + TP_W) continue;
        int len = h % 30 == 0 ? 14 : 7;
        line(L, x, base, x, base + len, h % 30 == 0 ? 2 : 1, C_TICK, LV_OPA_COVER);
        if (h % 90 == 0) {
            static const char *const N[] = {"N", "E", "S", "W"};
            text(L, &font_oxs_12, N[h / 90], (int)x - 10, base + 15, 20, LV_TEXT_ALIGN_CENTER, C_LABEL);
        }
    }
}

static lv_obj_t *layer(lv_obj_t *p, int x, int y, int w, int h, lv_event_cb_t cb)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, w, h);
    lv_obj_set_pos(o, x, y);
    lv_obj_add_event_cb(o, cb, LV_EVENT_DRAW_MAIN, NULL);
    return o;
}

static void create(lv_obj_t *p)
{
    s_batt = -1;
    s_has_g = s_has_lean = false;
    s_lat = s_lon = s_lean = 0;
    lv_obj_t *root = uk_box(p, UK_W, UK_W, 0, C_BG0, 0, LV_ALIGN_CENTER, 0, 0);
    s_bg = layer(root, 0, 0, UK_W, UK_W, bg_draw);
    s_pw = layer(root, PW_X0, PW_Y0, UK_W - PW_X0, PW_N * (PW_H + PW_GAP), pw_draw);
    s_tape = layer(root, TP_X, TP_Y, TP_W, TP_H + 14, tape_draw);
    s_gl = layer(root, GL_X - G_R - 8, G_Y - G_R - 8, 2 * G_R + 16, 2 * G_R + 16, gauge_draw);
    s_gr = layer(root, GR_X - G_R - 8, G_Y - G_R - 8, 2 * G_R + 16, 2 * G_R + 16, gauge_draw);
    s_ptr = layer(root, 0, 0, 20, 20, ptr_draw);
    s_lean = -1;   // 让 update 第一次一定摆指针

    // G 值文字压在小表左上（同参考：数字盖在表上）
    s_glat = uk_label(root, &font_oxs_22, C_ORANGE, LV_ALIGN_CENTER, GL_X - C - 4, G_Y - C + 2);
    s_glon = uk_label(root, &font_oxs_22, C_ORANGE, LV_ALIGN_CENTER, GR_X - C, G_Y - C + 2);

    // 车速：先一层暗橙偏 2 px 当投影，再一层亮橙
    s_speed = uk_label(root, &font_orbs_60, C_ORANGE, LV_ALIGN_CENTER, 2, SPEED_Y - C);
    lv_obj_set_style_text_letter_space(s_speed, 4, 0);

    for (int i = 0; i < 2; i++) {
        s_tire[i] = uk_label(root, &font_oxs_22, C_TEXT, LV_ALIGN_CENTER, i ? 108 : -100, BAR_Y - C);
        lv_label_set_text(s_tire[i], "--.-Bar");
    }
}

static void update(const ride_state_t *s)
{
    char b[16];
    bool ok = uk_speed_ok(s);
    if (ok) snprintf(b, sizeof b, "%02d", uk_speed(s) % 1000);
    uk_text(s_speed, "%s", ok ? b : "--");

    // G：两位小数，正值不带 +，单位 G
    bool g = s->has_g;
    float lat = g ? s->g_lat : 0, lon = g ? s->g_lon : 0;
    if (g) {
        uk_text(s_glat, "%.2fG", lat);
        uk_text(s_glon, "%.2fG", lon);
    } else {
        uk_text(s_glat, "-.--G");
        uk_text(s_glon, "-.--G");
    }
    if (g != s_has_g || fabsf(lat - s_lat) > 0.005f || fabsf(lon - s_lon) > 0.005f) {
        s_has_g = g;
        s_lat = lat;
        s_lon = lon;
        lv_obj_invalidate(s_gl);
        lv_obj_invalidate(s_gr);
    }

    // 压弯角指针
    bool hl = s->has_lean;
    float lean = hl ? fminf(60, fabsf(s->lean_deg)) : 0;
    if (hl != s_has_lean || fabsf(lean - s_lean) > 0.3f) {
        s_has_lean = hl;
        s_lean = lean;
        float a = RAD(SC_A0 + (SC_A1 - SC_A0) * lean / 60.0f);
        lv_obj_set_pos(s_ptr, (int)lroundf(C + SC_RP * cosf(a)) - 10, (int)lroundf(C + SC_RP * sinf(a)) - 10);
        lv_obj_invalidate(s_ptr);
    }

    int batt = s->sys_batt ? s->sys_batt_pct : -1;
    if (batt != s_batt) {
        s_batt = batt;
        lv_obj_invalidate(s_pw);
    }

    int hdg = s->pos_ok ? ((s->pos_hdg % 360) + 360) % 360 : 0;
    if (hdg != s_hdg) {
        s_hdg = hdg;
        lv_obj_invalidate(s_tape);
    }
}

const dial_t dial_moto_hud = {"hud", create, update, NULL, NULL, DIAL_MAIN, NULL, 0};
