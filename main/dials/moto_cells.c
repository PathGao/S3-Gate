// 摩托 · BMS 电芯电压网格：20 串单体电压 4 列 5 行，最低一格红底、最高一格绿底；
// 下面一排 MOS、均衡、T1–T4 温度。
// 单体电压和温度都还没进 ride_state（要接蓝牙 BMS），所以格子照画、读数全显示「--」，
// 没有数据时不标最高最低（标了就是假数据）。
// 底部「Back to menu」是真按钮（D56）：点屏幕底部 y ≥ BACK_Y0 的整条横带回表盘选择页（温度格不能点，热区可以盖住它的下半）。
#include "uk.h"
#include "app.h"

// 「Back to menu」：Montserrat SemiBold 15（粗、圆、字宽偏宽，用户要「粗扁圆」），main/fonts/font_lbl_msb_15.c
LV_FONT_DECLARE(font_lbl_msb_15);

#define C_BG     0x0E161A
#define C_CELL   0x111111
#define C_LOW    0xC74436   // 最低一格
#define C_HIGH   0x22864C   // 最高一格
#define C_TXT    0xECEFF0
#define C_IDX    0x7E8387   // 格子编号
#define C_GREY   0x8E9599   // SERIES、V / °C、温度标签
#define C_BACK   0xD0D5D5   // Back to menu

enum {
    SERIES = 20, COLS = 4,
    GX = 81, GY = 112, CW = 76, CH = 42, PX = 77, PY = 43,   // 电压格：左上角、格宽高、步进
    TY = 345, TH = 38, TW = 50,                               // 温度格
    BACK_Y0 = 370,                                            // 「Back to menu」热区上沿，到屏幕底 96 px（约 9 mm）
};

static lv_obj_t *s_cell[SERIES], *s_volt[SERIES], *s_temp[6];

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

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);

    text_at(p, &font_cn_12, C_GREY, UK_C, 60, "V/°C");
    // 标题行：Noto Sans SC Bold 12 放大 105%（大写高 9.5）
    lv_obj_t *title = text_at(p, &font_cnb_12, C_TXT, GX + 45, 91, "CELL VOLTAGE");
    scale_text(title, 269);
    lv_obj_t *series = text_at(p, &font_cnb_12, C_GREY, GX + 3 * PX + CW - 26, 91, "SERIES: --");
    scale_text(series, 269);

    for (int i = 0; i < SERIES; i++) {
        int x = GX + (i % COLS) * PX, y = GY + (i / COLS) * PY;
        s_cell[i] = uk_box(p, CW, CH, 3, C_CELL, 0, LV_ALIGN_TOP_LEFT, x, y);
        char idx[12];
        snprintf(idx, sizeof idx, "%02d", i + 1);
        text_at(p, &font_mm_10, C_IDX, x + CW / 2, y + 10, idx);
        s_volt[i] = text_at(p, &font_cnb_16, C_TXT, x + CW / 2, y + 28, "--");
    }

    static const char *const tl[6] = {"MOS", "BAL", "T1", "T2", "T3", "T4"};
    int span = GX + 3 * PX + CW - GX;
    for (int i = 0; i < 6; i++) {
        int cx = GX + span * (2 * i + 1) / 12;
        uk_box(p, TW, TH, 3, C_CELL, 0, LV_ALIGN_TOP_LEFT, cx - TW / 2, TY);
        text_at(p, &font_cnb_10, C_GREY, cx, 351, tl[i]);
        s_temp[i] = text_at(p, &font_cnb_16, C_TXT, cx, 370, "--");
    }
    text_at(p, &font_lbl_msb_15, C_BACK, UK_C, 419, "Back to menu");
}

static void update(const ride_state_t *s)
{
    (void)s;
    // 没有单体电压和温度的来源：读数「--」，格子都用普通底色
    for (int i = 0; i < SERIES; i++) {
        uk_text(s_volt[i], "--");
        uk_bg(s_cell[i], C_CELL);
    }
    for (int i = 0; i < 6; i++) uk_text(s_temp[i], "--");
}

static void tap(int x, int y)
{
    (void)x;
    if (y >= BACK_Y0) app_request_picker(-1);   // 框架在这次点按处理完以后才切页
}

const dial_t dial_moto_cells = {"cells", create, update, NULL, tap, DIAL_MAIN};
