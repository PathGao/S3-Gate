#pragma once
// 自行车表盘共用的配色和小部件，照 OpenRide 码表固件（GitHub PathGao/openride）的视觉规则：
// docs/design/visual.md 第 1、2 节和 firmware/ui/ui.c 的 theme_day / theme_night。
// 白天：白底、近黑大数字、直角格浅线分隔；夜间：深石板底、圆角深块、橙色发光读数。
// 橙色在白天只表示「路」（转向卡、转向横幅），夜间也用于读数。数字字体是 Roboto Condensed Bold（font_rc_*）。
#include "uk.h"
#include <math.h>
#include <stdlib.h>

// 白天（方向 C）
#define BK_D_BG     0xFFFFFF
#define BK_D_FG     0x141414
#define BK_D_FG2    0x545A62
#define BK_D_LINE   0xC9C4BB
#define BK_D_ACCENT 0xFF8A00
#define BK_D_OK     0x1A7F37
#define BK_D_ERR    0xD0103A

// 夜间（方向 B）
#define BK_N_BG     0x0E1114
#define BK_N_FG     0xF2F4F6
#define BK_N_FG2    0x8D97A1
#define BK_N_NUM    0xFF9A2E
#define BK_N_CARD   0x1A2026
#define BK_N_OK     0x3EDB5A
#define BK_N_ERR    0xFF4D6A

// 区间色，照 OpenRide firmware/ui/ui.c 的 ui_zone_rgb：下标 1..7 = Z1 灰、Z2 蓝、Z3 绿、Z4 黄、Z5 红、Z6 品红、Z7 紫。
// 心率和功率共用 Z1–Z5，功率多 Z6、Z7。白天整格铺这个色、上面写近黑数字；夜间块底一道色条。
// 区间号总是写在格名旁边，不只靠颜色表达状态。
static const uint32_t bk_zone_rgb[8] = {0, 0xD5D9DE, 0x74A8FF, 0x80D693, 0xFFE24D, 0xFF6F8A, 0xEB8AE6, 0xD2C2FF};

static inline int bk_zone(bool ok, int z) { return ok && z >= 1 && z <= 7 ? z : 0; }

// 「源在但没数据」的格名色（OpenRide C_WARN_TXT）：白天暗黄棕、夜间亮黄。OpenRide 里传感器连着、
// 这个量却过期或没发时，读数「--」、格名换这个色（ui_pages.c stale()）
#define BK_D_WARN_TXT 0x7A5F00
#define BK_N_WARN_TXT 0xFFD84A

// 功率平衡：OpenRide 写成「左/右」两个百分比（ui_fields.c UI_FMT_BAL，"%.0f/%.0f", 左, 100-左）。
// 数据是功率计 Cycling Power Measurement 的踏板功率平衡字段（pwr.c，左腿 %），功率计没发这个字段就是 0
static inline void bk_bal(lv_obj_t *l, const ride_state_t *s)
{
    if (s->has_power && s->power_bal) uk_text(l, "%d/%d", s->power_bal, 100 - s->power_bal);
    else uk_text(l, "--");
}

// 外圈区间环：替代 OpenRide 竖屏左边那根分区侧条（draw_zone_bar），圆屏上绕表盘外沿一圈。
// 内容是本次骑行在各区间的时长占比（zone_s；最近记的是心率时 5 段，功率时 7 段），
// 从 6 点钟起顺时针 Z1、Z2… 一段接一段铺满一圈；还没有累计时整圈是 base 色。外沿贴屏幕圆边，宽 BK_RING_W。
// 路名图（手机 'B' 栏 0，26 号粗体）在自行车表盘缩到约 77%，和 20 号动作字一样高。图片缩放，不算压字
#define BK_ROAD_SCALE 197

#define BK_RING_W 7
#define BK_RING_IN (UK_C - BK_RING_W)   // 环的内沿半径，表盘内容留在这个圆里
typedef struct {
    lv_obj_t *seg[7];
    int16_t a0[7], a1[7];
} bk_ring_t;

static inline void bk_ring_create(bk_ring_t *r, lv_obj_t *p, uint32_t base)
{
    lv_obj_t *b = uk_arc(p, UK_C, BK_RING_W, 0, 360, base, base);
    lv_obj_set_style_arc_rounded(b, false, LV_PART_MAIN);
    for (int z = 0; z < 7; z++) {
        lv_obj_t *a = uk_arc(p, UK_C, BK_RING_W, 90, 1, 0, bk_zone_rgb[z + 1]);
        lv_obj_set_style_arc_rounded(a, false, LV_PART_INDICATOR);
        uk_arc_set(a, 1000);
        uk_show(a, false);
        r->seg[z] = a;
        r->a0[z] = r->a1[z] = -1;
    }
}

static inline void bk_ring_set(bk_ring_t *r, const ride_state_t *s)
{
    int nz = s->zone_hr ? 5 : 7;
    uint32_t total = 0, acc = 0;
    for (int z = 0; z < nz; z++) total += s->zone_s[z];
    int a = 0;
    for (int z = 0; z < 7; z++) {
        int a0 = a;
        if (total && z < nz) {
            acc += s->zone_s[z];
            a = (int)((uint64_t)360 * acc / total);
        }
        if (a0 == r->a0[z] && a == r->a1[z]) continue;
        uk_show(r->seg[z], a > a0);
        if (a > a0) lv_arc_set_bg_angles(r->seg[z], a0, a);
        r->a0[z] = (int16_t)a0;
        r->a1[z] = (int16_t)a;
    }
}

// 圆里（环的内沿以内）第 y 行可用的半宽
static inline int bk_in_half(int y)
{
    int dy = y - UK_C;
    if (dy < -BK_RING_IN || dy > BK_RING_IN) return 0;
    return (int)sqrtf((float)(BK_RING_IN * BK_RING_IN - dy * dy));
}

// 坡度色（docs/free-climb.md 4.8，照 OpenRide model_grade_level）：下坡灰、<3 绿、3–6 黄、6–9 红、9–12 洋红、≥12 紫
static inline uint32_t bk_grade_rgb(float g)
{
    int lvl = g < 0 ? 1 : g < 3 ? 3 : g < 6 ? 4 : g < 9 ? 5 : g < 12 ? 6 : 7;
    return bk_zone_rgb[lvl];
}

// 圆屏上第 y 行可用的半宽（圆心到圆边的水平距离）
static inline int bk_half(int y)
{
    int dy = y - UK_C;
    return (int)sqrtf((float)(UK_C * UK_C - dy * dy));
}

// 数据格的格名（左上）和单位（右上），OpenRide 的格子版式。x0..x1 是格子左右边，y 是这一行字的顶
static inline void bk_cell_head(lv_obj_t *p, int x0, int x1, int y, const char *name, const char *unit, uint32_t c)
{
    lv_label_set_text(uk_label(p, &font_cn_24, c, LV_ALIGN_TOP_LEFT, x0, y), name);
    if (unit && *unit) lv_label_set_text(uk_label(p, &font_cn_24, c, LV_ALIGN_TOP_RIGHT, x1 - UK_W, y), unit);
}

// 骑行时间 H:MM:SS
static inline void bk_dur(lv_obj_t *l, bool ok, uint32_t s)
{
    if (ok) uk_text(l, "%d:%02d:%02d", (int)(s / 3600), (int)(s / 60 % 60), (int)(s % 60));
    else uk_text(l, "--:--");
}

// 距离：100 km 以内两位小数（OpenRide 的 DIST 格式），以上一位
static inline void bk_km(lv_obj_t *l, bool ok, float km)
{
    if (!ok) uk_text(l, "--");
    else uk_text(l, km < 100 ? "%.2f" : "%.1f", km);
}

// 车速一位小数
static inline void bk_kmh(lv_obj_t *l, bool ok, float kmh)
{
    if (ok) uk_text(l, "%.1f", kmh);
    else uk_text(l, "--");
}

// 顶部连接状态：圆点 + 文字，传感器连着用绿色，没连用红色
static inline lv_obj_t *bk_status(lv_obj_t *p, int y)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(o, 8, 0);
    lv_obj_align(o, LV_ALIGN_TOP_MID, 0, y);
    uk_dot(o, 6, 0, LV_ALIGN_DEFAULT, 0, 0);
    uk_label(o, &font_cn_24, 0, LV_ALIGN_DEFAULT, 0, 0);
    return o;
}

static inline void bk_status_set(lv_obj_t *o, const ride_state_t *s, uint32_t ok, uint32_t err, uint32_t txt)
{
    const char *msg = s->csc_connected ? "传感器" : s->phone_connected ? "手机测速" : "未连接";
    uint32_t c = s->csc_connected ? ok : s->phone_connected ? txt : err;
    uk_bg(lv_obj_get_child(o, 0), c);
    lv_obj_t *l = lv_obj_get_child(o, 1);
    uk_text(l, "%s", msg);
    uk_color(l, txt);
}
