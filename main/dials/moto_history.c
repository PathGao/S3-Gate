// 摩托 · 骑行历史曲线：最近 5 分钟车速（后台一直在记，speed_hist.h），画成曲线，带最高、平均。
// 电流、压差没有数据（没有 BMS），切到那两页显示「--」。点屏幕在三页之间切换。
// 底部「Back to menu」是真按钮（D27 O2、D56）：点屏幕底部 y ≥ BACK_Y0 的整条横带回表盘选择页。
#include <string.h>
#include <time.h>
#include "uk.h"
#include "app.h"
#include "sys.h"
#include "speed_hist.h"

// 副标题和「Back to menu」：Montserrat SemiBold（粗、圆、字宽偏宽，用户要「粗扁圆」），main/fonts/font_lbl_msb_*.c
LV_FONT_DECLARE(font_lbl_msb_11);
LV_FONT_DECLARE(font_lbl_msb_15);

#define BG        0x000505
#define WHITE     0xFFFFFF
#define SUB       0x83878C
#define TAB_BG    0x0F171B
#define TAB_ON    0x29333E
#define TAB_TXT   0xD7E2E8
#define LABEL     0xA9AEAE
#define AXIS      0xA3A8A8
#define GRID_TOP  0x1C2121
#define GRID      0x131818
#define CURVE     0x6BBEA2
#define TIME_DIM  0x5F6464
#define LIVE      0xBCC0C5
#define BACK      0xD0D5D5

enum {
    BUCKETS = SPEED_HIST_N,                  // 60 格 × 5 秒 = 5 分钟
    CH_X0 = 28, CH_X1 = 437,                 // 图表左右
    CH_TOP = 227, CH_MID = 279, CH_BOT = 331,
    BACK_Y0 = 370,                           // 「Back to menu」热区上沿：到屏幕底 96 px（约 9 mm），比字大
};

static speed_hist_t s_hist;   // 每次画之前从后台整份复制过来
static int s_page;          // 0 车速，1 电流，2 压差
static lv_obj_t *s_tab[3], *s_max, *s_avg, *s_unit, *s_top, *s_curve, *s_dot, *s_t0, *s_t1;
static DIAL_BSS lv_point_precise_t s_pts[BUCKETS];

// 按基线放文字：align -1 左边对齐 x，0 居中于 x，1 右边对齐 x
static lv_obj_t *txt(lv_obj_t *p, const lv_font_t *f, uint32_t c, int align, int x, int base, const char *s)
{
    int top = base - (f->line_height - f->base_line);
    lv_obj_t *l;
    if (align < 0) l = uk_label(p, f, c, LV_ALIGN_TOP_LEFT, x, top);
    else if (align > 0) l = uk_label(p, f, c, LV_ALIGN_TOP_RIGHT, x - UK_W, top);
    else l = uk_label(p, f, c, LV_ALIGN_TOP_MID, x - UK_C, top);
    lv_label_set_text(l, s);
    return l;
}

static void hline(lv_obj_t *p, int y, int h, uint32_t c)
{
    uk_box(p, CH_X1 - CH_X0 + 1, h, 0, c, 0, LV_ALIGN_TOP_LEFT, CH_X0, y);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, BG, 0, LV_ALIGN_CENTER, 0, 0);

    txt(p, &font_cnb_20, WHITE, 0, 233, 67, "Ride history");
    txt(p, &font_lbl_msb_11, SUB, 0, 233, 93, "5 min · Tap to switch");

    static const char *const names[] = {"Speed", "Current", "DIFF"};
    static const int tx[] = {97, 190, 285};
    for (int i = 0; i < 3; i++) {
        s_tab[i] = uk_box(p, 87, 36, 6, TAB_BG, 0, LV_ALIGN_TOP_LEFT, tx[i], 109);
        lv_obj_t *l = uk_label(s_tab[i], &font_cnb_14, TAB_TXT, LV_ALIGN_CENTER, 0, 0);
        lv_label_set_text(l, names[i]);
    }

    txt(p, &font_cnb_12, LABEL, -1, 140, 192, "MAX");
    s_max = txt(p, &font_bc_40, WHITE, -1, 181, 194, "--");
    txt(p, &font_cnb_12, LABEL, -1, 281, 192, "AVG");
    s_avg = txt(p, &font_bc_40, WHITE, -1, 324, 194, "--");

    s_unit = txt(p, &font_cnb_12, AXIS, -1, 30, 220, "km/h");
    s_top = txt(p, &font_cnb_12, AXIS, 1, 436, 220, "MAX --");

    hline(p, CH_TOP - 1, 2, GRID_TOP);
    hline(p, CH_MID - 1, 2, GRID);
    hline(p, CH_BOT - 1, 2, GRID);

    s_curve = lv_line_create(p);
    lv_obj_set_style_line_width(s_curve, 3, 0);
    lv_obj_set_style_line_color(s_curve, lv_color_hex(CURVE), 0);
    lv_obj_set_style_line_rounded(s_curve, true, 0);
    s_dot = uk_dot(p, 2, CURVE, LV_ALIGN_TOP_LEFT, 0, 0);
    uk_show(s_dot, false);

    s_t0 = txt(p, &font_cnb_12, TIME_DIM, -1, 41, 357, "--:--");
    txt(p, &font_cnb_12, LIVE, 0, 233, 357, "LIVE");
    s_t1 = txt(p, &font_cnb_12, TIME_DIM, 1, 425, 357, "--:--");
    txt(p, &font_lbl_msb_15, BACK, 0, 233, 407, "Back to menu");

}

static void draw(void)
{
    for (int i = 0; i < 3; i++)
        uk_bg(s_tab[i], i == s_page ? TAB_ON : TAB_BG);
    static const char *const units[] = {"km/h", "A", "V"};
    uk_text(s_unit, "%s", units[s_page]);

    float vmax = 0, avg = 0;
    bool have = speed_hist_stats(&s_hist, uk_now_ms, &vmax, &avg);
    if (s_page != 0 || !have) {
        uk_text(s_max, "--");
        uk_text(s_avg, "--");
        uk_text(s_top, "MAX --");
        lv_line_set_points(s_curve, s_pts, 0);
        uk_show(s_dot, false);
        return;
    }
    uk_text(s_max, "%.1f", vmax);
    uk_text(s_avg, "%.1f", avg);
    uk_text(s_top, "MAX %.1f", vmax);

    // 最右一格是现在；顶线 = 窗口内最高，底线 = 0。按格子平均值连线，空格断开时只画连续的最后一段
    // 曲线要平滑：画线前对相邻 5 格做滑动平均（只影响画法，MAX/AVG 用原始值）
    float top = vmax > 1 ? vmax : 1;
    float raw[BUCKETS];
    int k = 0;
    for (int j = BUCKETS - 1; j >= 0; j--) {
        if (!speed_hist_at(&s_hist, uk_now_ms, BUCKETS - 1 - j, &raw[k], NULL)) break;
        s_pts[k].x = CH_X0 + (CH_X1 - CH_X0) * j / (BUCKETS - 1);
        k++;
    }
    for (int a = 0; a < k; a++) {
        float acc = 0;
        int m = 0;
        for (int b = a - 2; b <= a + 2; b++) {
            if (b < 0 || b >= k) continue;
            acc += raw[b];
            m++;
        }
        s_pts[a].y = CH_BOT - (CH_BOT - CH_TOP) * (acc / m) / top;
    }
    lv_line_set_points(s_curve, s_pts, k);
    uk_show(s_dot, k == 1);
    if (k == 1) lv_obj_set_pos(s_dot, (int)s_pts[0].x - 2, (int)s_pts[0].y - 2);
}

static void update(const ride_state_t *s)
{
    (void)s;
    ride_hist_get(&s_hist);
    struct tm t;
    if (sys_clock(&t)) {
        uk_text(s_t1, "%d:%02d", t.tm_hour, t.tm_min);
        int m = (t.tm_hour * 60 + t.tm_min + 24 * 60 - 5) % (24 * 60);
        uk_text(s_t0, "%d:%02d", m / 60, m % 60);
    } else {
        uk_text(s_t0, "--:--");
        uk_text(s_t1, "--:--");
    }
    draw();
}

static void tap(int x, int y)
{
    (void)x;
    if (y >= BACK_Y0) {
        app_request_picker(-1);   // 框架在这次点按处理完以后才切页
        return;
    }
    s_page = (s_page + 1) % 3;
    draw();
}

const dial_t dial_moto_history = {"history", create, update, NULL, tap, DIAL_MAIN};
