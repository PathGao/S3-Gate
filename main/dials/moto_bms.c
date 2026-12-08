// 摩托 · 电池 BMS 总电压大字。两套配色，点一下屏幕切换：
//   0 = 深色（02）：中文标签；1 = 浅色（01）：粉底、英文标签、底部深色条。
// 设计上接蓝牙 BMS（蚂蚁保护板）读总压、压差、循环、容量、电流、功率。这些都还没进 ride_state，
// 所以连接状态、设备名、电量和六个读数都显示「--」，位置照样留着。底部「更多 / MORE」原本是
// 进菜单的按钮，这里不做按钮，那个位置放一项现在就有数据的读数：温度（板载传感器估算的环境温度，
// has_cabin / cabin_c；电池冷了容量和放电能力都会掉，和电池页相关）。以后 BMS 接进来，这一格换成电池温度。
// 浅色版底部的深色条照画，温度放在条里。
// 02 是仰拍：屏幕圆按 x=600、x=460 两条竖弦和右缘拟合（圆心 473,510，半径 296），版面在这个圆里量。
#include "uk.h"
#include "app.h"

#ifndef MOTO_BMS_PAL
#define MOTO_BMS_PAL 0
#endif

typedef struct {
    uint32_t bg, status, info, info_hi, big, unit, val, label;
    const lv_font_t *f_val, *f_label, *f_unit;
    int s_val, s_label;                // 等比缩放，256 = 100%（只许 230–282）
    const char *labels[5];
    int big_x, big_y, unit_x, unit_y;  // 大字中心、单位 V 中心
    int vx[5], vy[5], lx[5], ly[5];    // 五个读数和标签的中心：压差、循环、总容量、电流、功率
    int status_y, info_y, bar_y;       // bar_y = 0 没有底部深色条
    const char *more_label;            // 底部（「更多」的位置）一行：标签 + 温度
    const lv_font_t *f_more_label, *f_more_val;
    uint32_t more_label_c, more_val_c;
    int more_y;
} pal_t;

static const pal_t PAL[2] = {
    {   // 0 深色
        .bg = 0x161A1F, .status = 0x4FA06C, .info = 0x91909D, .info_hi = 0x4FA06C,
        .big = 0xCEC3E4, .unit = 0xCBC8D2, .val = 0xC9C1D3, .label = 0x9894A4,
        .f_val = &font_mb_20, .s_val = 282, .f_unit = &font_cnb_14, .f_label = &font_cn_20, .s_label = 230,
        .labels = {"压差", "循环", "总容量", "电流", "功率"},
        .big_x = 228, .big_y = 204, .unit_x = 352, .unit_y = 245,
        // 两行各自水平对齐，左右对称于屏幕中线
        .vx = {97, 233, 369, 165, 301}, .vy = {304, 304, 304, 356, 356},
        .lx = {97, 233, 369, 165, 301}, .ly = {329, 329, 329, 381, 381},
        .status_y = 74, .info_y = 101, .bar_y = 0,
        .more_label = "温度", .f_more_label = &font_cn_20, .f_more_val = &font_mb_20,
        .more_label_c = 0x9894A4, .more_val_c = 0xC9C1D3, .more_y = 436,
    },
    {   // 1 浅色
        .bg = 0xE8CCE6, .status = 0x45935A, .info = 0x94808F, .info_hi = 0x94808F,
        .big = 0x1C1619, .unit = 0x2D1D2A, .val = 0x44363F, .label = 0xA0889C,
        .f_val = &lv_font_montserrat_20, .s_val = 231, .f_unit = &font_cnb_14, .f_label = &font_cn_12, .s_label = 256,
        .labels = {"DIFF", "CYCLE", "TOTAL", "CURRENT", "POWER"},
        .big_x = 235, .big_y = 208, .unit_x = 353, .unit_y = 246,
        .vx = {101, 233, 360, 162, 290}, .vy = {308, 308, 308, 357, 357},
        .lx = {101, 233, 360, 162, 290}, .ly = {331, 331, 331, 380, 380},
        .status_y = 74, .info_y = 105, .bar_y = 408,
        .more_label = "TEMP", .f_more_label = &lv_font_montserrat_14, .f_more_val = &lv_font_montserrat_20,
        .more_label_c = 0xA9A1A7, .more_val_c = 0xECE6EA, .more_y = 433,
    },
};

static int s_pal = MOTO_BMS_PAL;
static lv_obj_t *s_root, *s_big, *s_val[5], *s_temp;
static DIAL_BSS ride_state_t s_last;

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, t);
    return l;
}

// 字不许非等比压窄或拉宽，等比也只许 90%–110%
static void scale_text(lv_obj_t *l, int scale)
{
    if (scale == 256) return;
    lv_obj_set_style_transform_pivot_x(l, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(l, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(l, LV_CLAMP(231, scale, 281), 0);
}

static void build(lv_obj_t *p)
{
    const pal_t *P = &PAL[s_pal];
    s_root = p;
    uk_box(p, UK_W, UK_W, 0, P->bg, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    if (P->bar_y) uk_box(p, UK_W, UK_W - P->bar_y, 0, 0x282427, 0, LV_ALIGN_TOP_LEFT, 0, P->bar_y);

    // 连接状态、设备名 | 信号 | 电量：BMS 没接进来，全是「--」
    text_at(p, s_pal ? &font_mb_20 : &font_cnb_16, P->status, UK_C, P->status_y, "--");
    lv_obj_t *info = lv_obj_create(p);
    lv_obj_remove_style_all(info);
    lv_obj_set_size(info, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(info, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(info, 10, 0);
    lv_obj_align(info, LV_ALIGN_CENTER, 0, P->info_y - UK_C);
    const lv_font_t *fi = s_pal ? &lv_font_montserrat_14 : &font_mb_20;
    const char *parts[] = {"--", "|", "--", "|", "--%"};
    int nparts = s_pal ? 3 : 5;
    for (int i = 0; i < nparts; i++) {
        const char *t = s_pal && i == 2 ? "--%" : parts[i];
        uint32_t c = (!s_pal && i == 2) ? P->info_hi : P->info;
        lv_obj_t *l = uk_label(info, fi, c, LV_ALIGN_DEFAULT, 0, 0);
        lv_label_set_text(l, t);
    }

    s_big = text_at(p, &font_bc_140, P->big, P->big_x, P->big_y, "--");
    text_at(p, P->f_unit, P->unit, P->unit_x, P->unit_y, "V");

    static const char *const units[5] = {"V", "AH", "AH", "A", "W"};
    for (int i = 0; i < 5; i++) {
        char t[8];
        snprintf(t, sizeof t, "--%.*s", 2, units[i]);
        s_val[i] = text_at(p, P->f_val, P->val, P->vx[i], P->vy[i], t);
        scale_text(s_val[i], P->s_val);
        scale_text(text_at(p, P->f_label, P->label, P->lx[i], P->ly[i], P->labels[i]), P->s_label);
    }

    // 「更多」的位置：一行「温度 23°C」，标签和读数底边对齐、整行居中
    lv_obj_t *more = lv_obj_create(p);
    lv_obj_remove_style_all(more);
    lv_obj_remove_flag(more, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(more, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(more, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(more, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(more, 8, 0);
    lv_label_set_text(uk_label(more, P->f_more_label, P->more_label_c, LV_ALIGN_DEFAULT, 0, 0), P->more_label);
    s_temp = uk_label(more, P->f_more_val, P->more_val_c, LV_ALIGN_DEFAULT, 0, 0);
    lv_label_set_text(s_temp, "--°C");
    lv_obj_align(more, LV_ALIGN_CENTER, 0, P->more_y - UK_C);
}

static void update(const ride_state_t *s)
{
    s_last = *s;
    // BMS 数据还没有来源：总压和读数一直是「--」
    uk_text(s_big, "--");
    int cabin = 0;
    if (ride_cabin_c(s, &cabin)) uk_text(s_temp, "%d°C", cabin);
    else uk_text(s_temp, "--°C");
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

const dial_t dial_moto_bms = {"bms", create, update, NULL, tap, DIAL_MAIN, &s_pal, 2};
