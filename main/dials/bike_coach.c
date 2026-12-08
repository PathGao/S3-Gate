// 自行车 · 教练页（docs/phone-app-design.md 第 5.5.4 节）：骑行模型的结果放在一页上。自己设计：
//   外圈      W'bal 环（270°，缺口朝下）：剩余 > 50% 绿、25–50% 黄、< 25% 红；顶上「W'bal 78%」。没功率计或没 CP/W' 时 --
//   中间      当前功率大字：在目标带内绿、低于蓝、高于红；没有目标带时白。没功率计时显示估算功率，后面标「估」
//   功率下面  「目标 210-240 W」和一条刻度：刻度范围是目标中值的 0.5–1.5 倍，浅色段是目标带，竖标是当前功率
//   下方两格  档位、踏频：有换挡建议时格名换成「换轻」/「换重」（橙色），值是建议换到的档位和换后踏频；
//             平时是推算的当前档位和当前踏频
//   底部      区间色块「区间 Z3」（区间色底），没有区间时灰底「区间 --」；估算功率给的区间后面标「估」
// 换挡建议已经在下方两格里，不再叠 shift_chip（第 5.5.4 节的叠加表也没列这页）。
// 深色底（同 bike_cards 的夜间色），圆外不放东西。只从 ride_state 读，没有定时器和动画。
#include <math.h>
#include "uk.h"
#include "app.h"
#include "bike.h"

#define RING_R 229
#define RING_W 14
#define GAUGE_X0 103
#define GAUGE_W 260
#define GAUGE_Y 286
#define GAUGE_H 8
#define MARK_W 4
#define MARK_H 24
#define CELL_DX 76          // 两格中心离圆心的水平距离
#define CELL_Y 318
#define PILL_W 156
#define PILL_H 38
#define PILL_Y 404

#define C_TRACK 0x2A3138
#define C_BAND  0xC8D0D8
#define C_LOW   0x4C9BFF    // 低于目标带
#define C_WARN  0xFFD23F    // W'bal 25–50%

static lv_obj_t *s_ring, *s_wb_val, *s_pow, *s_unit, *s_est, *s_tgt, *s_gauge, *s_band, *s_mark;
static lv_obj_t *s_name[2], *s_val[2], *s_pill, *s_zone;

static lv_obj_t *row(lv_obj_t *p, int y, int gap, lv_flex_align_t cross)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_CENTER, cross, cross);
    lv_obj_set_style_pad_column(o, gap, 0);
    lv_obj_align(o, LV_ALIGN_TOP_MID, 0, y);
    return o;
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, BK_N_BG, 0, LV_ALIGN_CENTER, 0, 0);
    s_ring = uk_arc(p, RING_R, RING_W, 135, 270, C_TRACK, BK_N_OK);
    lv_obj_set_style_arc_rounded(s_ring, true, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(s_ring, true, LV_PART_INDICATOR);

    // 顶上 W'bal 百分比
    lv_obj_t *r = row(p, 40, 8, LV_FLEX_ALIGN_END);
    lv_label_set_text(uk_label(r, &font_cn_24, BK_N_FG2, LV_ALIGN_DEFAULT, 0, 0), "W'bal");
    s_wb_val = uk_label(r, &font_mb_28, BK_N_FG, LV_ALIGN_DEFAULT, 0, 0);

    // 当前功率：数字 + W + 估
    r = row(p, 92, 6, LV_FLEX_ALIGN_END);
    s_pow = uk_label(r, &font_rcb_120, BK_N_FG, LV_ALIGN_DEFAULT, 0, 0);
    lv_obj_t *side = lv_obj_create(r);
    lv_obj_remove_style_all(side);
    lv_obj_remove_flag(side, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(side, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(side, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(side, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(side, 4, 0);
    lv_obj_set_style_pad_bottom(side, 22, 0);   // W 的底对齐数字底（font_rcb_120 数字下面留白约 22 px）
    s_est = uk_box(side, 30, 30, 6, 0xFFB000, 0, LV_ALIGN_DEFAULT, 0, 0);
    lv_label_set_text(uk_label(s_est, &font_cnb_20, 0x141414, LV_ALIGN_CENTER, 0, 0), "估");
    s_unit = uk_label(side, &font_mb_28, BK_N_FG2, LV_ALIGN_DEFAULT, 0, 0);
    lv_label_set_text(s_unit, "W");

    // 目标带
    r = row(p, 236, 10, LV_FLEX_ALIGN_END);
    lv_label_set_text(uk_label(r, &font_cn_24, BK_N_FG2, LV_ALIGN_DEFAULT, 0, 0), "目标");
    s_tgt = uk_label(r, &font_mb_28, BK_N_FG, LV_ALIGN_DEFAULT, 0, 0);
    s_gauge = uk_box(p, GAUGE_W, GAUGE_H, GAUGE_H / 2, C_TRACK, 0, LV_ALIGN_TOP_LEFT, GAUGE_X0, GAUGE_Y);
    s_band = uk_box(p, 10, GAUGE_H, GAUGE_H / 2, C_BAND, 0, LV_ALIGN_TOP_LEFT, GAUGE_X0, GAUGE_Y);
    s_mark = uk_box(p, MARK_W, MARK_H, 2, BK_N_FG, 0, LV_ALIGN_TOP_LEFT, GAUGE_X0, GAUGE_Y + GAUGE_H / 2 - MARK_H / 2);

    // 档位、踏频两格（格名 + 值，都按格中心对齐）
    for (int i = 0; i < 2; i++) {
        int dx = i ? CELL_DX : -CELL_DX;
        s_name[i] = uk_label(p, &font_cn_24, BK_N_FG2, LV_ALIGN_TOP_MID, dx, CELL_Y);
        s_val[i] = uk_label(p, &font_mb_28, BK_N_FG, LV_ALIGN_TOP_MID, dx, CELL_Y + 34);
    }
    uk_box(p, 2, 62, 0, C_TRACK, 0, LV_ALIGN_TOP_MID, 0, CELL_Y + 4);   // 两格中间的竖线

    // 底部区间色块
    s_pill = uk_box(p, PILL_W, PILL_H, PILL_H / 2, C_TRACK, 0, LV_ALIGN_TOP_MID, 0, PILL_Y);
    s_zone = uk_label(s_pill, &font_cnb_20, 0x141414, LV_ALIGN_CENTER, 0, 0);
}

// 功率在刻度上的 x（刻度 = 目标中值的 0.5–1.5 倍，超出夹到两端）
static int gauge_x(float w, float mid)
{
    float t = (w / mid - 0.5f);
    return GAUGE_X0 + (int)lroundf(LV_CLAMP(0.0f, t, 1.0f) * GAUGE_W);
}

static void update(const ride_state_t *s)
{
    bool on = s->model_on;

    // W'bal
    bool wb = on && !isnan(s->wbal_j) && s->wp_j > 0;
    if (wb) {
        int pct = (int)lroundf(LV_CLAMP(0.0f, s->wbal_j / s->wp_j * 100, 100.0f));
        uint32_t c = pct > 50 ? BK_N_OK : pct >= 25 ? C_WARN : BK_N_ERR;
        uk_arc_set(s_ring, pct * 10);
        uk_arc_color(s_ring, c);
        uk_text(s_wb_val, "%d%%", pct);
        uk_color(s_wb_val, c);
    } else {
        uk_arc_set(s_ring, 0);
        uk_text(s_wb_val, "--");
        uk_color(s_wb_val, BK_N_FG2);
    }

    // 当前功率：功率计优先，没有时用骑行模型的估算值
    bool est = !s->has_power && on && s->pwr_est && !isnan(s->power_est_w);
    bool pw_ok = s->has_power || est;
    float pw = s->has_power ? (float)s->power_w : est ? s->power_est_w : 0;
    bool band = on && !isnan(s->tgt_lo_w) && !isnan(s->tgt_hi_w) && s->tgt_hi_w > 0;
    uint32_t pc = BK_N_FG;
    if (pw_ok && band) pc = pw < s->tgt_lo_w ? C_LOW : pw > s->tgt_hi_w ? BK_N_ERR : BK_N_OK;
    if (pw_ok) uk_text(s_pow, "%d", (int)lroundf(pw));
    else uk_text(s_pow, "--");
    uk_color(s_pow, pc);
    uk_show(s_est, est);

    // 目标带
    uk_show(s_band, band);
    uk_show(s_mark, band && pw_ok);
    if (band) {
        uk_text(s_tgt, "%d-%d W", (int)lroundf(s->tgt_lo_w), (int)lroundf(s->tgt_hi_w));
        float mid = (s->tgt_lo_w + s->tgt_hi_w) / 2;
        int x0 = gauge_x(s->tgt_lo_w, mid), x1 = gauge_x(s->tgt_hi_w, mid);
        lv_obj_set_x(s_band, x0);
        lv_obj_set_width(s_band, LV_MAX(GAUGE_H, x1 - x0));
        if (pw_ok) {
            lv_obj_set_x(s_mark, gauge_x(pw, mid) - MARK_W / 2);
            uk_bg(s_mark, pc);
        }
    } else {
        uk_text(s_tgt, "--");
    }

    // 档位、踏频：有建议时是建议值（橙色），平时是当前值
    bool adv = on && (s->shift_dir == 1 || s->shift_dir == 2);
    uk_text(s_name[0], "%s", adv ? (s->shift_dir == 1 ? "换重" : "换轻") : "档位");
    uk_color(s_name[0], adv ? BK_D_ACCENT : BK_N_FG2);
    uk_text(s_name[1], "%s", "踏频");
    uint8_t gf = adv ? s->shift_f : s->gear_f, gr = adv ? s->shift_r : s->gear_r;
    if (on && gf && gr) uk_text(s_val[0], "%dx%d", gf, gr);
    else uk_text(s_val[0], "--");
    uk_color(s_val[0], adv ? BK_D_ACCENT : BK_N_FG);
    bool tc = adv && s->tgt_cad > 0;
    if (tc) uk_text(s_val[1], "%d", s->tgt_cad);
    else if (s->csc_connected && s->cadence_rpm >= 0) uk_text(s_val[1], "%d", (int)lroundf(s->cadence_rpm));
    else uk_text(s_val[1], "--");
    uk_color(s_val[1], tc ? BK_D_ACCENT : BK_N_FG);

    // 区间
    int z = on ? s->zone : s->has_power ? s->power_zone : 0;
    z = bk_zone(true, z);
    uk_bg(s_pill, z ? bk_zone_rgb[z] : C_TRACK);
    if (z) uk_text(s_zone, est ? "区间 Z%d 估" : "区间 Z%d", z);
    else uk_text(s_zone, "区间 --");
    uk_color(s_zone, z ? 0x141414 : BK_N_FG2);
}

const dial_t dial_bike_coach = {"coach", create, update, NULL, NULL, DIAL_MAIN, NULL, 0};
