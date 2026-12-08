// 汽车 · 彩色波形时钟：中间时间和电量百分比，四周八条彩色波形线（内圈青蓝 → 外圈粉红）。
// 波形跟着音乐跳（main/music_spec.h：手机频谱优先，没有就用仪表麦克风）：每条线的半径 = 底半径 + 幅度 × 频谱，
// 频谱从 12 点（低音）沿两边对称排到 6 点（高音），一条比一条错开几度，线的颜色、宽度、层次不变。
// 没有频谱时八条线是同心圆；演示固件没收到过频谱时静止在一组固定形状（内外两条线逐 5° 给半径，8 阶傅里叶平滑）。
// 每条线下面垫一条宽的半透明同色线，做出线间的暗色底和外圈的光晕。
#include <math.h>
#include <string.h>
#include "uk.h"
#include "app.h"
#include "sys.h"
#include "music_spec.h"

#define C_BG    0x100C18
#define C_TIME  0xF0EEFA
#define C_PCT   0xB6ACD7

enum {
    N_LINE = 8, N_PT = 181,          // 每 2° 一个点，首尾重合闭合
    CX = UK_C, CY = UK_C + 2,
    LINE_W = 3, GLOW_W = 10,
};

// 最内一条（青蓝）和最外一条（粉红）线的半径，从 0°（3 点钟）起每 5° 一个，顺时针
static const uint8_t R_IN[72] = {
    137, 133, 126, 118, 110, 102, 96, 92, 90, 89, 90, 91, 93, 96, 99, 103, 107, 110, 112, 113, 112, 110, 108, 107,
    107, 109, 111, 114, 115, 115, 113, 110, 106, 102, 98, 94, 91, 89, 88, 89, 92, 98, 106, 115, 124, 131, 136, 137,
    136, 132, 128, 125, 123, 122, 122, 123, 122, 121, 118, 115, 113, 111, 110, 111, 112, 115, 119, 124, 129, 134, 137, 139,
};
static const uint8_t R_OUT[72] = {
    150, 149, 149, 147, 146, 144, 142, 141, 142, 143, 146, 150, 154, 157, 160, 162, 163, 163, 162, 158, 153, 147, 139, 132,
    125, 120, 117, 118, 120, 124, 129, 134, 139, 143, 147, 150, 152, 154, 156, 158, 160, 162, 165, 169, 172, 174, 173, 170,
    165, 158, 150, 143, 139, 139, 142, 149, 157, 165, 172, 178, 182, 184, 184, 183, 181, 177, 173, 168, 162, 158, 154, 152,
};

// 由内到外
static const uint32_t LINE_C[N_LINE] = {
    0x30B0F0, 0x3C80F0, 0x6A50F0, 0xA048F0, 0xD048E8, 0xF040D8, 0xF440C8, 0xF43CB0,
};

static lv_obj_t *s_time, *s_pct;
static DIAL_BSS lv_point_precise_t s_pts[N_LINE][N_PT];
static lv_obj_t *s_glow[N_LINE], *s_line[N_LINE];

// 跟音乐跳：最内、最外一条的底半径和满格幅度（中间几条线性插值），相邻两条错开的角度
#define SPEC_R_IN 100.0f
#define SPEC_R_OUT 136.0f
#define SPEC_A_IN 30.0f
#define SPEC_A_OUT 48.0f
#define SPEC_PHASE 4.0f
static ms_view_t s_view;
static float s_drawn[MS_MAX];   // 上次画的高度，没变不重算
static bool s_drawn_ok;
static float s_cos[N_PT], s_sin[N_PT];

// 周期三次插值（Catmull-Rom），deg 任意
static float table_at(const uint8_t *t, float deg)
{
    float f = deg / 5.0f;
    int i = (int)floorf(f);
    float u = f - i;
    float p0 = t[(i + 71) % 72], p1 = t[i % 72], p2 = t[(i + 1) % 72], p3 = t[(i + 2) % 72];
    return p1 + 0.5f * u * (p2 - p0 + u * (2 * p0 - 5 * p1 + 4 * p2 - p3 + u * (3 * (p1 - p2) + p3 - p0)));
}

static lv_obj_t *wave_line(lv_obj_t *p, const lv_point_precise_t *pts, int w, uint32_t c, lv_opa_t opa)
{
    lv_obj_t *l = lv_line_create(p);
    lv_obj_set_pos(l, 0, 0);
    lv_obj_set_size(l, UK_W, UK_W);
    lv_line_set_points(l, pts, N_PT);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(c), 0);
    lv_obj_set_style_line_opa(l, opa, 0);
    lv_obj_set_style_line_rounded(l, true, 0);
    return l;
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);

    for (int k = 0; k < N_LINE; k++) {
        for (int j = 0; j < N_PT; j++) {
            float deg = (float)(j % (N_PT - 1)) * 2.0f;
            float ri = table_at(R_IN, deg), ro = table_at(R_OUT, deg);
            float r = ri + (ro - ri) * k / (N_LINE - 1);
            float a = deg * 3.14159265f / 180.0f;
            s_pts[k][j] = (lv_point_precise_t){CX + r * cosf(a), CY + r * sinf(a)};
        }
    }
    // 先铺光晕，再画线
    // 光晕用不透明的预混色（线色 45% + 底色），半透明折线在每段接头处会叠出亮点
    for (int k = 0; k < N_LINE; k++) {
        lv_color_t g = lv_color_mix(lv_color_hex(LINE_C[k]), lv_color_hex(C_BG), 115);
        s_glow[k] = wave_line(p, s_pts[k], GLOW_W, lv_color_to_u32(g) & 0xFFFFFF, LV_OPA_COVER);
    }
    for (int k = 0; k < N_LINE; k++) s_line[k] = wave_line(p, s_pts[k], LINE_W, LINE_C[k], LV_OPA_COVER);
    for (int j = 0; j < N_PT; j++) {
        float a = (float)(j % (N_PT - 1)) * 2.0f * 3.14159265f / 180.0f;
        s_cos[j] = cosf(a);
        s_sin[j] = sinf(a);
    }
    ms_view_reset(&s_view);
    s_drawn_ok = false;
    music_spec_want(true);

    s_time = uk_label(p, &font_rjb_40, C_TIME, LV_ALIGN_CENTER, 2, 210 - UK_C);
    lv_label_set_text(s_time, "--:--");

    s_pct = uk_label(p, &font_rjb_23, C_PCT, LV_ALIGN_CENTER, 1, 258 - UK_C);
    lv_label_set_text(s_pct, "--");
}

// 线形跟频谱
static void lines(const ride_state_t *s)
{
    if (music_spec_demo() && ms_view_never(s)) return;   // 演示固件：保留固定形状
    if (ms_view_step(&s_view, s, uk_now_ms)) uk_anim_for(200);   // 还在动（有数据或正在落回平线）就接着刷
    if (s_drawn_ok && memcmp(s_drawn, s_view.v, sizeof s_drawn) == 0) return;
    memcpy(s_drawn, s_view.v, sizeof s_drawn);
    s_drawn_ok = true;
    for (int k = 0; k < N_LINE; k++) {
        float base = SPEC_R_IN + (SPEC_R_OUT - SPEC_R_IN) * k / (N_LINE - 1);
        float amp = SPEC_A_IN + (SPEC_A_OUT - SPEC_A_IN) * k / (N_LINE - 1);
        for (int j = 0; j < N_PT; j++) {
            // 离 12 点（270°）的角度 → 频谱位置 (1 - cos)/2：12 点 0、6 点 1，两头导数为 0，上下接缝处不起尖
            float d = ((float)(j % (N_PT - 1)) * 2.0f - 270.0f + SPEC_PHASE * k) * 3.14159265f / 180.0f;
            float r = base + amp * ms_view_at(&s_view, 0.5f - 0.5f * cosf(d));
            s_pts[k][j] = (lv_point_precise_t){CX + r * s_cos[j], CY + r * s_sin[j]};
        }
        lv_line_set_points(s_glow[k], s_pts[k], N_PT);
        lv_line_set_points(s_line[k], s_pts[k], N_PT);
    }
}

static void update(const ride_state_t *s)
{
    lines(s);
    struct tm t;
    if (sys_clock(&t)) uk_text(s_time, "%02d:%02d", t.tm_hour, t.tm_min);
    else uk_text(s_time, "--:--");
    if (s->obd_connected && s->has_fuel) uk_text(s_pct, "%d%%", LV_CLAMP(0, s->fuel_pct, 100));
    else uk_text(s_pct, "--");
}

static void destroy(void) { music_spec_want(false); }

const dial_t dial_car_wave = {"wave", create, update, destroy, NULL, DIAL_MAIN};
