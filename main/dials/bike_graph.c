// 自行车 · 图形化字段。两套版面，点屏幕切换：
// 0 银灰：踏频（进度条）、功率（7 区间条 + 当前区间▼）、车速（底部最近 5 分钟车速面积图，
//   历史在后台一直记，和 moto_history 共用 speed_hist.h），每个字段右边是 Avg / Max。
// 1 白底：从上到下车速（数字 + Avg/Max + 最近 5 分钟车速面积图）、
//   功率（数字 + Avg/Max + 7 区间条）、心率（数字 + Avg/Max + 5 区间条），最下两格踏频、坡度。
// 平均值、踏频、功率和心率的最高值由表盘自己累计（显示本表盘期间）；车速平均 = 里程 / 骑行时间，最高 = max_kmh。
// 配色 0：按 560×740 矩形屏排版，坐标缩放 ×0.63、水平居中，整体下移 45 px 进圆内。
// 圆屏适配（D34 后用户意见）：第三行（车速）整体上移 10 px；面积图不再铺满矩形屏宽、0 km/h 也不再落在圆外，
// 改成 0 km/h = y 420，横向只占 y 420 处的圆内弦长（左右各留 4 px），最右的「现在」不会被圆切掉；
// 每列面积从数据一直填到画布底，基线以下由圆边收成弧形下巴。
// 骑行模型的目标功率带（docs/phone-app-design.md 第 5.5.4 节）：区间条上框出一段目标带，框的颜色看当前功率：
// 在带内绿、低于蓝、高于红。区间条每格等宽，瓦数按 FTP（ride_state.ftp_w）在格内线性折算（Coggan 区间边界 55/75/90/105/120/150%，
// Z7 画到 200%）。没有目标带（tgt_lo_w/hi_w 是 NaN）或不知道 FTP 时不画。没有功率计时功率数字显示骑行模型的估算值，
// 后面标「估」（Avg/Max 不计估算值）。
#include <math.h>
#include <string.h>
#include "uk.h"
#include "app.h"
#include "bike.h"
#include "climb_view.h"
#include "shift_chip.h"
#include "speed_hist.h"

#define K 0.63f
#define RX(x) ((int)lroundf(56.5f + K * (x)))     // 矩形屏 x → 画布
#define RY(y) ((int)lroundf(45 + K * (y)))        // 矩形屏 y → 画布（下移 45）

// 两种版面共用一套颜色（底色、文字、分隔线、区间色块、黄条、图标、面积图），只写这一份
typedef struct {
    uint32_t bg, text, line, bar, bar_dark, marker;
    uint32_t zone[7];   // 功率 7 区间；心率 5 区间直接用其中第 2–6 格（同一组蓝、绿、黄、橙、红）
    uint32_t ic_cad, ic_pow, ic_spd, ic_hr, chart_fill, chart_edge;
} pal_t;

// 目标带框：在带内绿、低于蓝、高于红
#define BAND_OK 0x0E9F3A
#define BAND_LOW 0x1E64FF
#define BAND_HIGH 0xE0102A
enum { BAND_BORDER = 3, BAND_PAD = 5 };

// 颜色：
// 底色 EFEFEF 是 RGB565 下三通道相等的中性浅灰；分隔线两种版面都用黑色（用户定）
static const pal_t C = {
    .bg = 0xEFEFEF, .text = 0x000000, .line = 0x000000, .marker = 0x000000,
    .bar = 0xE8CF72, .bar_dark = 0xB59E52,
    .zone = {0x1EC8E6, 0x1A82F5, 0x22C35F, 0xE8CF72, 0xF07E70, 0xE83C68, 0x7A5CF5},
    .ic_cad = 0xE0B13A, .ic_pow = 0x6A5AE8, .ic_spd = 0x1E78D2, .ic_hr = 0xE0407F,
    .chart_fill = 0x8CC4FA, .chart_edge = 0x1A82F5,
};

enum { LAB_GAP = 5, MK_W = 24, MK_H = 24, HIST = SPEED_HIST_N, CAD_FULL = 150, CHART_TOP = 352 };
enum { CHART_BOT = 420, CHART_X0 = 98, CHART_X1 = 368 };   // 0 km/h 的 y；横向 = y 420 处圆内弦（94..372）各收 4 px
enum { ROW3_DY = -10 };   // 第三行上移，给面积图腾高度
static const int zx[8] = {7, 85, 164, 242, 320, 398, 476, 549};   // 区间条各格左边（矩形屏 x），格宽 = 下一格左边 - 5

// 瓦数在区间条上的 x（画布）：按 FTP 的比例落到哪一格，格内线性
static int zone_x(float w, int ftp)
{
    static const float b[8] = {0, 0.55f, 0.75f, 0.90f, 1.05f, 1.20f, 1.50f, 2.0f};
    float r = LV_CLAMP(0.0f, w / ftp, 2.0f);
    int i = 0;
    while (i < 6 && r >= b[i + 1]) i++;
    float x0 = RX(zx[i]), x1 = RX(zx[i + 1] - 5);
    return (int)lroundf(x0 + (x1 - x0) * (r - b[i]) / (b[i + 1] - b[i]));
}

static speed_hist_t s_hist;   // 每次 update 从后台整份复制过来
// 面积图范围：左右、顶（窗口内最高）、0 km/h 的 y、面积往下填到哪
static int s_cx0, s_cx1, s_ctop, s_cbot, s_cfill;

static int s_pal;
static DIAL_BSS ride_state_t s_last;
static lv_obj_t *s_bg, *s_lines[2], *s_bar, *s_bar_dark, *s_zone[7], *s_marker, *s_chart;
static lv_obj_t *s_val[3], *s_avg[3], *s_max[3], *s_lab[6];
static lv_obj_t *s_icon[3];
static lv_obj_t *s_band, *s_est;   // 目标带框、「估」
// 自己累计的平均、最高（踏频、功率）
static float s_cad_sum, s_pow_sum, s_hr_sum;
static int s_cad_n, s_pow_n, s_cad_max, s_pow_max, s_hr_n, s_hr_max;
static lv_obj_t *s_root;
static bool s_switching;   // 点屏幕换配色时重建版面，平均和最高接着累计

static lv_obj_t *txt(lv_obj_t *p, const lv_font_t *f, int align, int x, int base)
{
    int top = base - (f->line_height - f->base_line);
    if (align < 0) return uk_label(p, f, 0, LV_ALIGN_TOP_LEFT, x, top);
    if (align > 0) return uk_label(p, f, 0, LV_ALIGN_TOP_RIGHT, x - UK_W, top);
    return uk_label(p, f, 0, LV_ALIGN_TOP_MID, x - UK_C, top);
}

// Avg/Max 数字：Barlow Condensed Bold 30（font_bc_30d，带「.」「-」）
static lv_obj_t *s_val_lab[6];

static void val_text(lv_obj_t *l, const char *s)
{
    uk_text(l, "%s", s);
    // 标签「Avg:」「Max:」紧跟在数字左边（数字右对齐，标签随数字宽度走）
    for (int i = 0; i < 6; i++) {
        if (!s_val_lab[i] || (i % 2 ? s_max[i / 2] : s_avg[i / 2]) != l) continue;
        lv_obj_update_layout(l);
        lv_obj_set_x(s_val_lab[i], lv_obj_get_x2(l) - lv_obj_get_width(l) - LAB_GAP - UK_W);
    }
}

// ---- 图标：简化的矢量画法 ----
static void icon_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    int kind = (int)(intptr_t)lv_event_get_user_data(e);
    lv_layer_t *L = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    float cx = (a.x1 + a.x2 + 1) / 2.0f, cy = (a.y1 + a.y2 + 1) / 2.0f;
    const pal_t *P = &C;
    lv_draw_arc_dsc_t ad;
    lv_draw_arc_dsc_init(&ad);
    lv_draw_line_dsc_t ld;
    lv_draw_line_dsc_init(&ld);
    ld.round_start = ld.round_end = 1;
    // 尺寸（画布上：踏频圈半径约 10、哑铃长约 27、码表弧外径约 14）
    if (kind == 0) {            // 踏频：开口圆 + 从圆心伸出的曲柄 + 端头踏板 + 左下短底线
        ad.color = ld.color = lv_color_hex(P->ic_cad);
        ad.center.x = (int32_t)cx; ad.center.y = (int32_t)cy;
        ad.radius = 10; ad.width = 3; ad.start_angle = 330; ad.end_angle = 285;
        lv_draw_arc(L, &ad);
        ld.width = 3;
        ld.p1.x = cx; ld.p1.y = cy; ld.p2.x = cx + 8; ld.p2.y = cy - 9;
        lv_draw_line(L, &ld);
        ld.p1.x = cx + 4; ld.p1.y = cy - 12; ld.p2.x = cx + 12; ld.p2.y = cy - 6;
        lv_draw_line(L, &ld);
        ld.p1.x = cx - 11; ld.p1.y = cy + 11; ld.p2.x = cx - 3; ld.p2.y = cy + 11;
        lv_draw_line(L, &ld);
    } else if (kind == 1) {     // 功率：斜放的哑铃，每头两片圆头杠片
        const float f = 1.15f;
        ld.color = lv_color_hex(P->ic_pow);
        float ux = 0.7071f, uy = -0.7071f, vx = 0.7071f, vy = 0.7071f;
        ld.width = 3;
        ld.p1.x = cx - 8 * f * ux; ld.p1.y = cy - 8 * f * uy; ld.p2.x = cx + 8 * f * ux; ld.p2.y = cy + 8 * f * uy;
        lv_draw_line(L, &ld);
        ld.width = 4;
        static const float plate[4][2] = {{-10, 5.5f}, {-5.5f, 7.5f}, {5.5f, 7.5f}, {10, 5.5f}};
        for (int i = 0; i < 4; i++) {
            float t = plate[i][0] * f, h = plate[i][1] * f;
            ld.p1.x = cx + t * ux - h * vx; ld.p1.y = cy + t * uy - h * vy;
            ld.p2.x = cx + t * ux + h * vx; ld.p2.y = cy + t * uy + h * vy;
            lv_draw_line(L, &ld);
        }
    } else if (kind == 3) {     // 心率：心形轮廓 + 里面一段心电折线
        const float f = 1.25f;
        ad.color = ld.color = lv_color_hex(P->ic_hr);
        ad.radius = (uint16_t)lroundf(5.5f * f); ad.width = 3;
        ad.center.x = (int32_t)lroundf(cx - 5 * f); ad.center.y = (int32_t)lroundf(cy - 3 * f);
        ad.start_angle = 135; ad.end_angle = 0;
        lv_draw_arc(L, &ad);
        ad.center.x = (int32_t)lroundf(cx + 5 * f);
        ad.start_angle = 180; ad.end_angle = 45;
        lv_draw_arc(L, &ad);
        ld.width = 3;
        ld.p1.x = cx - 8.9f * f; ld.p1.y = cy + 0.9f * f; ld.p2.x = cx; ld.p2.y = cy + 10 * f;
        lv_draw_line(L, &ld);
        ld.p1.x = cx + 8.9f * f;
        lv_draw_line(L, &ld);
        static const float ecg[6][2] = {{-7, 1}, {-3, 1}, {-1, -4}, {2, 5}, {4, 1}, {7, 1}};
        ld.width = 2;
        for (int i = 0; i < 5; i++) {
            ld.p1.x = cx + ecg[i][0] * f; ld.p1.y = cy + ecg[i][1] * f;
            ld.p2.x = cx + ecg[i + 1][0] * f; ld.p2.y = cy + ecg[i + 1][1] * f;
            lv_draw_line(L, &ld);
        }
    } else {                    // 车速：仪表弧 + 指针 + 圆心
        ad.color = ld.color = lv_color_hex(P->ic_spd);
        ad.center.x = (int32_t)cx; ad.center.y = (int32_t)cy;
        ad.radius = 14; ad.width = 3; ad.start_angle = 150; ad.end_angle = 30;
        lv_draw_arc(L, &ad);
        ld.width = 3;
        ld.p1.x = cx; ld.p1.y = cy; ld.p2.x = cx + 6; ld.p2.y = cy - 6;
        lv_draw_line(L, &ld);
        lv_draw_rect_dsc_t rd;
        lv_draw_rect_dsc_init(&rd);
        rd.bg_color = ld.color;
        rd.radius = LV_RADIUS_CIRCLE;
        lv_area_t c = {(int32_t)cx - 2, (int32_t)cy - 2, (int32_t)cx + 2, (int32_t)cy + 2};
        lv_draw_rect(L, &rd, &c);
    }
}

static lv_obj_t *icon(lv_obj_t *p, int kind, int cx, int cy)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, 40, 40);
    lv_obj_set_pos(o, cx - 20, cy - 20);
    lv_obj_add_event_cb(o, icon_draw, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)kind);
    return o;
}

// ---- 车速面积图：最右是现在，顶 = 窗口内最高，0 = 矩形屏底 ----
static void chart_draw(lv_event_t *e)
{
    lv_layer_t *L = lv_event_get_layer(e);
    const pal_t *P = &C;
    float v[HIST], top = 1;
    int k = 0;
    for (int j = 0; j < HIST; j++) {      // j = 0 最老
        if (!speed_hist_at(&s_hist, uk_now_ms, HIST - 1 - j, &v[k], NULL)) { k = 0; continue; }   // 断了从后面重新连
        if (v[k] > top) top = v[k];
        k++;
    }
    if (k < 2) return;
    const float cw = s_cx1 - s_cx0;
    float x0 = s_cx1 - cw * (k - 1) / (HIST - 1);
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color = lv_color_hex(P->chart_fill);
    lv_draw_rect_dsc_t rd;
    lv_draw_rect_dsc_init(&rd);
    rd.bg_color = lv_color_hex(P->chart_fill);
    lv_draw_line_dsc_t ld;
    lv_draw_line_dsc_init(&ld);
    ld.color = lv_color_hex(P->chart_edge);
    ld.width = 2;
    for (int j = 0; j + 1 < k; j++) {
        float xa = x0 + cw * j / (HIST - 1), xb = x0 + cw * (j + 1) / (HIST - 1);
        float ya = s_cbot - (s_cbot - s_ctop) * v[j] / top;
        float yb = s_cbot - (s_cbot - s_ctop) * v[j + 1] / top;
        // 下面整块用矩形（相邻两格重叠 1 px，没有接缝），上面斜的部分用一个三角
        float yl = ya > yb ? ya : yb;
        d.p[0].x = xa; d.p[0].y = ya; d.p[1].x = xb; d.p[1].y = yb;
        d.p[2].x = ya < yb ? xa : xb; d.p[2].y = yl + 1;
        lv_draw_triangle(L, &d);
        lv_area_t r = {(int32_t)floorf(xa), (int32_t)floorf(yl) - 1, (int32_t)ceilf(xb), s_cfill};
        lv_draw_rect(L, &rd, &r);
        ld.p1.x = xa; ld.p1.y = ya; ld.p2.x = xb; ld.p2.y = yb;
        lv_draw_line(L, &ld);
    }
}

// 当前功率区间上方的黑色倒三角
static void marker_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color = lv_color_hex(C.marker);
    d.p[0].x = a.x1; d.p[0].y = a.y1;
    d.p[1].x = a.x2 + 1; d.p[1].y = a.y1;
    d.p[2].x = (a.x1 + a.x2 + 1) / 2.0f; d.p[2].y = a.y2 + 1;
    lv_draw_triangle(lv_event_get_layer(e), &d);
}

static void apply_pal(void)
{
    const pal_t *P = &C;
    lv_obj_set_style_bg_color(s_bg, lv_color_hex(P->bg), 0);
    for (int i = 0; i < 2; i++) uk_bg(s_lines[i], P->line);
    uk_bg(s_bar, P->bar);
    uk_bg(s_bar_dark, P->bar_dark);
    for (int i = 0; i < 7; i++) uk_bg(s_zone[i], P->zone[i]);
    lv_obj_invalidate(s_marker);
    for (int i = 0; i < 3; i++) {
        uk_color(s_val[i], P->text);
        uk_color(s_avg[i], P->text);
        uk_color(s_max[i], P->text);
        lv_obj_invalidate(s_icon[i]);
    }
    for (int i = 0; i < 6; i++) uk_color(s_lab[i], P->text);
    lv_obj_invalidate(s_chart);
}

static lv_obj_t *s_chip;   // 换挡提示条（shift_chip.c）

static void create0(lv_obj_t *p)
{
    s_cx0 = CHART_X0; s_cx1 = CHART_X1; s_ctop = CHART_TOP; s_cbot = CHART_BOT; s_cfill = CHART_BOT;   // 和版面 1 一样，填充到 0 km/h 为止
    s_bg = uk_box(p, UK_W, UK_W, 0, 0, 0, LV_ALIGN_CENTER, 0, 0);
    s_chart = lv_obj_create(p);
    lv_obj_remove_style_all(s_chart);
    lv_obj_remove_flag(s_chart, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_chart, UK_W, UK_W);
    lv_obj_add_event_cb(s_chart, chart_draw, LV_EVENT_DRAW_MAIN, NULL);

    // 踏频条：上面亮的是当前，下面暗的细条是平均
    s_bar = uk_box(p, 10, RY(175) - RY(130), 0, 0, 0, LV_ALIGN_TOP_LEFT, RX(8), RY(130));
    s_bar_dark = uk_box(p, 10, RY(190) - RY(176), 0, 0, 0, LV_ALIGN_TOP_LEFT, RX(8), RY(176));
    s_lines[0] = uk_box(p, UK_W, 2, 0, 0, 0, LV_ALIGN_TOP_LEFT, 0, RY(191));
    s_lines[1] = uk_box(p, UK_W, 2, 0, 0, 0, LV_ALIGN_TOP_LEFT, 0, RY(365));

    for (int i = 0; i < 7; i++)
        s_zone[i] = uk_box(p, RX(zx[i + 1] - 5) - RX(zx[i]), RY(365) - RY(321), 0, 0, 0,
                           LV_ALIGN_TOP_LEFT, RX(zx[i]), RY(321));
    s_marker = lv_obj_create(p);
    lv_obj_remove_style_all(s_marker);
    lv_obj_remove_flag(s_marker, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_marker, MK_W, MK_H);
    lv_obj_add_event_cb(s_marker, marker_draw, LV_EVENT_DRAW_MAIN, NULL);
    s_band = uk_box(p, 10, RY(365) - RY(321) + 2 * BAND_PAD, 4, 0, 0, LV_ALIGN_TOP_LEFT, 0, RY(321) - BAND_PAD);
    lv_obj_set_style_bg_opa(s_band, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_band, BAND_BORDER, 0);

    static const int ybase[3] = {89, 262, 466};           // 主数字底
    static const int xnum[3] = {96, 74, 92};              // 主数字左
    static const int yavg[3] = {59, 232, 440}, ymax[3] = {106, 278, 483};
    for (int i = 0; i < 3; i++) {
        int dy = i == 2 ? ROW3_DY : 0;
        s_val[i] = txt(p, &font_bc_48, -1, RX(xnum[i]), RY(ybase[i]) + dy);
        s_avg[i] = txt(p, &font_bc_30d, 1, RX(528), RY(yavg[i]) + dy);
        s_max[i] = txt(p, &font_bc_30d, 1, RX(528), RY(ymax[i]) + dy);
        s_lab[2 * i] = txt(p, &font_cn_20, 1, RX(479), RY(yavg[i]) + dy);
        s_lab[2 * i + 1] = txt(p, &font_cn_20, 1, RX(455), RY(ymax[i]) + dy);
        lv_label_set_text(s_lab[2 * i], "Avg:");
        lv_label_set_text(s_lab[2 * i + 1], "Max:");
        s_val_lab[2 * i] = s_lab[2 * i];
        s_val_lab[2 * i + 1] = s_lab[2 * i + 1];
    }
    s_icon[0] = icon(p, 0, RX(53), RY(71));
    s_icon[1] = icon(p, 1, RX(35), RY(236));
    s_icon[2] = icon(p, 2, RX(52), RY(456) + ROW3_DY);
    // 「估」：功率数字右边，和数字底对齐（x 在 update 里跟着数字宽度走）
    s_est = uk_box(p, 30, 30, 6, 0xFFB000, 0, LV_ALIGN_TOP_LEFT, 0, RY(262) - 30);
    lv_label_set_text(uk_label(s_est, &font_cnb_20, 0x141414, LV_ALIGN_CENTER, 0, 0), "估");
    apply_pal();
}

static void update0(const ride_state_t *s)
{
    char b[16];
    int full = RX(552) - RX(8);

    // 踏频
    bool cad = s->csc_connected && s->cadence_rpm >= 0;
    if (cad) {
        int c = (int)lroundf(s->cadence_rpm);
        s_cad_sum += c;
        s_cad_n++;
        if (c > s_cad_max) s_cad_max = c;
        uk_text(s_val[0], "%d", c);
        snprintf(b, sizeof b, "%d", (int)lroundf(s_cad_sum / s_cad_n));
        val_text(s_avg[0], b);
        snprintf(b, sizeof b, "%d", s_cad_max);
        val_text(s_max[0], b);
        lv_obj_set_width(s_bar, LV_MAX(1, full * LV_MIN(c, CAD_FULL) / CAD_FULL));
        lv_obj_set_width(s_bar_dark, LV_MAX(1, (int)(full * LV_MIN(s_cad_sum / s_cad_n, CAD_FULL) / CAD_FULL)));
    } else {
        uk_text(s_val[0], "--");
        val_text(s_avg[0], "--");
        val_text(s_max[0], "--");
        lv_obj_set_width(s_bar, 0);
        lv_obj_set_width(s_bar_dark, 0);
    }

    // 功率（没有功率计时用骑行模型的估算值，标「估」，不进 Avg/Max）
    bool est = !s->has_power && s->model_on && s->pwr_est && !isnan(s->power_est_w);
    uk_show(s_est, est);
    if (est) {
        uk_text(s_val[1], "%d", (int)lroundf(s->power_est_w));
        val_text(s_avg[1], "--");
        val_text(s_max[1], "--");
        lv_obj_update_layout(s_val[1]);
        lv_obj_set_x(s_est, lv_obj_get_x2(s_val[1]) + 8);
    } else if (s->has_power) {
        s_pow_sum += s->power_w;
        s_pow_n++;
        if (s->power_w > s_pow_max) s_pow_max = s->power_w;
        uk_text(s_val[1], "%d", s->power_w);
        snprintf(b, sizeof b, "%d", (int)lroundf(s_pow_sum / s_pow_n));
        val_text(s_avg[1], b);
        snprintf(b, sizeof b, "%d", s_pow_max);
        val_text(s_max[1], b);
    } else {
        uk_text(s_val[1], "--");
        val_text(s_avg[1], "--");
        val_text(s_max[1], "--");
    }
    int z = s->has_power ? s->power_zone : est ? s->zone : 0;
    uk_show(s_marker, z >= 1 && z <= 7);
    if (z >= 1 && z <= 7) {
        lv_obj_update_layout(s_zone[z - 1]);
        lv_area_t za;
        lv_obj_get_coords(s_zone[z - 1], &za);
        lv_obj_set_pos(s_marker, (za.x1 + za.x2 + 1) / 2 - MK_W / 2, RY(303));   // ▼尖端插进区间条
    }

    // 目标带
    bool band = s->model_on && !isnan(s->tgt_lo_w) && !isnan(s->tgt_hi_w) && s->tgt_hi_w > 0 && s->ftp_w > 0;
    uk_show(s_band, band);
    if (band) {
        int x0 = zone_x(s->tgt_lo_w, s->ftp_w) - BAND_PAD, x1 = zone_x(s->tgt_hi_w, s->ftp_w) + BAND_PAD;
        lv_obj_set_x(s_band, x0);
        lv_obj_set_width(s_band, x1 - x0);
        float pw = s->has_power ? (float)s->power_w : est ? s->power_est_w : NAN;
        uint32_t c = isnan(pw) ? C.marker : pw < s->tgt_lo_w ? BAND_LOW : pw > s->tgt_hi_w ? BAND_HIGH : BAND_OK;
        lv_obj_set_style_border_color(s_band, lv_color_hex(c), 0);
    }

    // 车速
    if (uk_speed_ok(s)) {
        uk_text(s_val[2], "%.1f", s->speed_kmh);
        float avg = s->ride_s ? s->trip_km * 3600 / s->ride_s : s->speed_kmh;
        snprintf(b, sizeof b, "%.1f", avg);
        val_text(s_avg[2], b);
        snprintf(b, sizeof b, "%.1f", s->max_kmh);
        val_text(s_max[2], b);
    } else {
        uk_text(s_val[2], "--");
        val_text(s_avg[2], "--");
        val_text(s_max[2], "--");
    }
    lv_obj_invalidate(s_chart);
}

// ---- 配色 1（白底）：车速、功率、心率三行，最下踏频、坡度两格 ----
enum { W_X0 = 34, W_X1 = 432,              // 两条区间条的左右（y 348 处圆内弦 30..436 各收 4 px）
       W_ICON_X = 100, W_NUM_X = 124, W_AVG_R = 380,
       W_ROW1 = 106, W_LINE = 158,         // 车速数字底、车速和功率之间的分隔线
       W_CH_TOP = 116, W_CH_BOT = 154, W_CH_X0 = 52, W_CH_X1 = 414,   // 车速面积图
       W_ROW2 = 212, W_BAR2 = 222, W_ROW3 = 302, W_BAR3 = 312, W_BAR_H = 26,
       W_CELL = 338, W_LAB = 368, W_BIG = 426, W_SEP_X = 232 };

static lv_obj_t *s1_val[3], *s1_avg[3], *s1_max[3], *s1_lab[6], *s1_cad, *s1_grade;
static lv_obj_t *s1_zone[7], *s1_hrz[5], *s1_hr_mk;
static int s1_zone_x(int i, int n) { return W_X0 + (W_X1 - W_X0) * i / n; }
enum { MK1_W = 18, MK1_H = 14 };   // 配色 1 的 ▼

static lv_obj_t *marker(lv_obj_t *p)
{
    lv_obj_t *m = lv_obj_create(p);
    lv_obj_remove_style_all(m);
    lv_obj_remove_flag(m, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(m, MK1_W, MK1_H);
    lv_obj_add_event_cb(m, marker_draw, LV_EVENT_DRAW_MAIN, NULL);
    return m;
}

// ▼ 尖端插进区间条一半，指着第 z 格（1 起）。比配色 0 的小，不碰上面的数字
static void marker_at(lv_obj_t *m, int z, int n, int bar_y)
{
    uk_show(m, z >= 1 && z <= n);
    if (z >= 1 && z <= n)
        lv_obj_set_pos(m, (s1_zone_x(z - 1, n) + s1_zone_x(z, n)) / 2 - MK1_W / 2, bar_y - MK1_H / 2);
}

static void create1(lv_obj_t *p)
{
    const pal_t *P = &C;
    s_cx0 = W_CH_X0; s_cx1 = W_CH_X1; s_ctop = W_CH_TOP; s_cbot = W_CH_BOT; s_cfill = W_CH_BOT;
    uk_box(p, UK_W, UK_W, 0, P->bg, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    s_chart = lv_obj_create(p);
    lv_obj_remove_style_all(s_chart);
    lv_obj_remove_flag(s_chart, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_chart, UK_W, UK_W);
    lv_obj_add_event_cb(s_chart, chart_draw, LV_EVENT_DRAW_MAIN, NULL);
    uk_box(p, UK_W, 2, 0, P->line, 0, LV_ALIGN_TOP_LEFT, 0, W_LINE);

    for (int i = 0; i < 7; i++)
        s1_zone[i] = uk_box(p, s1_zone_x(i + 1, 7) - s1_zone_x(i, 7), W_BAR_H, 0, P->zone[i], 0,
                            LV_ALIGN_TOP_LEFT, s1_zone_x(i, 7), W_BAR2);
    for (int i = 0; i < 5; i++)
        s1_hrz[i] = uk_box(p, s1_zone_x(i + 1, 5) - s1_zone_x(i, 5), W_BAR_H, 0, P->zone[i + 1], 0,
                           LV_ALIGN_TOP_LEFT, s1_zone_x(i, 5), W_BAR3);
    s_marker = marker(p);
    s1_hr_mk = marker(p);
    // 目标带框（功率区间条上），和配色 0 同样的规则
    s_band = uk_box(p, 10, W_BAR_H + 2 * BAND_PAD, 4, 0, 0, LV_ALIGN_TOP_LEFT, 0, W_BAR2 - BAND_PAD);
    lv_obj_set_style_bg_opa(s_band, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_band, BAND_BORDER, 0);

    static const int base[3] = {W_ROW1, W_ROW2, W_ROW3};
    static const int kind[3] = {2, 1, 3};   // 车速、功率、心率图标
    for (int i = 0; i < 3; i++) {
        s1_val[i] = txt(p, &font_bc_48, -1, W_NUM_X, base[i]);
        s1_avg[i] = txt(p, &font_bc_30d, 1, W_AVG_R, base[i] - 28);
        s1_max[i] = txt(p, &font_bc_30d, 1, W_AVG_R, base[i]);
        s1_lab[2 * i] = txt(p, &font_cn_20, 1, W_AVG_R - 50, base[i] - 28);
        s1_lab[2 * i + 1] = txt(p, &font_cn_20, 1, W_AVG_R - 50, base[i]);
        lv_label_set_text(s1_lab[2 * i], "Avg");
        lv_label_set_text(s1_lab[2 * i + 1], "Max");
        uk_color(s1_val[i], P->text);
        uk_color(s1_avg[i], P->text);
        uk_color(s1_max[i], P->text);
        uk_color(s1_lab[2 * i], P->text);
        uk_color(s1_lab[2 * i + 1], P->text);
        s_icon[i] = icon(p, kind[i], W_ICON_X, base[i] - 17);
    }
    // 底部两格：踏频、坡度
    uk_box(p, 2, UK_W - W_CELL, 0, P->line, 0, LV_ALIGN_TOP_LEFT, W_SEP_X - 1, W_CELL);
    lv_obj_t *l = txt(p, &font_cn_20, 0, 165, W_LAB);
    lv_label_set_text(l, "踏频");
    uk_color(l, P->text);
    l = txt(p, &font_cn_20, 0, 300, W_LAB);
    lv_label_set_text(l, "坡度");
    uk_color(l, P->text);
    s1_cad = txt(p, &font_bc_68, 0, 165, W_BIG);
    s1_grade = txt(p, &font_bc_68, 0, 300, W_BIG);
    uk_color(s1_cad, P->text);
    uk_color(s1_grade, P->text);
    s_est = uk_box(p, 30, 30, 6, 0xFFB000, 0, LV_ALIGN_TOP_LEFT, 0, W_ROW2 - 30);
    lv_label_set_text(uk_label(s_est, &font_cnb_20, 0x141414, LV_ALIGN_CENTER, 0, 0), "估");
}

// 「Avg」「Max」标签紧跟在数字左边
static void set_am(int i, const char *avg, const char *max)
{
    lv_obj_t *v[2] = {s1_avg[i], s1_max[i]};
    const char *t[2] = {avg, max};
    for (int k = 0; k < 2; k++) {
        uk_text(v[k], "%s", t[k]);
        lv_obj_update_layout(v[k]);
        lv_obj_set_x(s1_lab[2 * i + k], lv_obj_get_x2(v[k]) - lv_obj_get_width(v[k]) - LAB_GAP - UK_W);
    }
}

static void update1(const ride_state_t *s)
{
    char a[16], m[16];
    // 车速
    if (uk_speed_ok(s)) {
        uk_text(s1_val[0], "%.1f", s->speed_kmh);
        snprintf(a, sizeof a, "%.1f", s->ride_s ? s->trip_km * 3600 / s->ride_s : s->speed_kmh);
        snprintf(m, sizeof m, "%.1f", s->max_kmh);
        set_am(0, a, m);
    } else {
        uk_text(s1_val[0], "--");
        set_am(0, "--", "--");
    }
    lv_obj_invalidate(s_chart);

    // 功率（没有功率计时用骑行模型的估算值，标「估」，不进 Avg/Max）
    bool est = !s->has_power && s->model_on && s->pwr_est && !isnan(s->power_est_w);
    uk_show(s_est, est);
    if (est) {
        uk_text(s1_val[1], "%d", (int)lroundf(s->power_est_w));
        set_am(1, "--", "--");
        lv_obj_update_layout(s1_val[1]);
        lv_obj_set_x(s_est, lv_obj_get_x2(s1_val[1]) + 8);
    } else if (s->has_power) {
        s_pow_sum += s->power_w;
        s_pow_n++;
        if (s->power_w > s_pow_max) s_pow_max = s->power_w;
        uk_text(s1_val[1], "%d", s->power_w);
        snprintf(a, sizeof a, "%d", (int)lroundf(s_pow_sum / s_pow_n));
        snprintf(m, sizeof m, "%d", s_pow_max);
        set_am(1, a, m);
    } else {
        uk_text(s1_val[1], "--");
        set_am(1, "--", "--");
    }
    marker_at(s_marker, s->has_power ? s->power_zone : est ? s->zone : 0, 7, W_BAR2);
    bool band = s->model_on && !isnan(s->tgt_lo_w) && !isnan(s->tgt_hi_w) && s->tgt_hi_w > 0 && s->ftp_w > 0;
    uk_show(s_band, band);
    if (band) {
        // 瓦数按 FTP 落到等宽的 7 格里，格内线性（同配色 0 的 zone_x，只是格子位置不同）
        static const float b[8] = {0, 0.55f, 0.75f, 0.90f, 1.05f, 1.20f, 1.50f, 2.0f};
        int xs[2];
        float ws[2] = {s->tgt_lo_w, s->tgt_hi_w};
        for (int k = 0; k < 2; k++) {
            float r = LV_CLAMP(0.0f, ws[k] / s->ftp_w, 2.0f);
            int i = 0;
            while (i < 6 && r >= b[i + 1]) i++;
            float x0 = s1_zone_x(i, 7), x1 = s1_zone_x(i + 1, 7);
            xs[k] = (int)lroundf(x0 + (x1 - x0) * (r - b[i]) / (b[i + 1] - b[i]));
        }
        lv_obj_set_x(s_band, xs[0] - BAND_PAD);
        lv_obj_set_width(s_band, xs[1] - xs[0] + 2 * BAND_PAD);
        float pw = s->has_power ? (float)s->power_w : est ? s->power_est_w : NAN;
        uint32_t c = isnan(pw) ? C.marker : pw < s->tgt_lo_w ? BAND_LOW : pw > s->tgt_hi_w ? BAND_HIGH : BAND_OK;
        lv_obj_set_style_border_color(s_band, lv_color_hex(c), 0);
    }

    // 心率
    if (s->has_hr) {
        s_hr_sum += s->hr_bpm;
        s_hr_n++;
        if (s->hr_bpm > s_hr_max) s_hr_max = s->hr_bpm;
        uk_text(s1_val[2], "%d", s->hr_bpm);
        snprintf(a, sizeof a, "%d", (int)lroundf(s_hr_sum / s_hr_n));
        snprintf(m, sizeof m, "%d", s_hr_max);
        set_am(2, a, m);
    } else {
        uk_text(s1_val[2], "--");
        set_am(2, "--", "--");
    }
    marker_at(s1_hr_mk, s->has_hr ? s->hr_zone : 0, 5, W_BAR3);

    // 踏频、坡度
    if (s->csc_connected && s->cadence_rpm >= 0) uk_text(s1_cad, "%d", (int)lroundf(s->cadence_rpm));
    else uk_text(s1_cad, "--");
    float g = climb_view_grade(s, uk_now_ms);
    if (isnan(g)) uk_text(s1_grade, "--");
    else uk_text(s1_grade, "%.1f", g);
}

static void create(lv_obj_t *p)
{
    // 平均和最高只算本表盘这一次显示期间，换进来重新累计（点屏幕换配色不清）
    if (!s_switching) {
        s_cad_sum = s_pow_sum = s_hr_sum = 0;
        s_cad_n = s_pow_n = s_cad_max = s_pow_max = s_hr_n = s_hr_max = 0;
    }
    s_root = p;
    if (s_pal) create1(p);
    else create0(p);
    s_chip = shift_chip_create(p, 10);
}

static void update(const ride_state_t *s)
{
    s_last = *s;
    shift_chip_update(s_chip, s);
    ride_hist_get(&s_hist);
    if (s_pal) update1(s);
    else update0(s);
}

static void tap(int x, int y)
{
    (void)x;
    (void)y;
    s_pal = !s_pal;
    lv_obj_clean(s_root);
    s_switching = true;
    create(s_root);
    s_switching = false;
    update(&s_last);
}

const dial_t dial_bike_graph = {"graph", create, update, NULL, tap, DIAL_MAIN, &s_pal, 2};
