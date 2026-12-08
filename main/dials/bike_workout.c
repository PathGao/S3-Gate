// 自行车 · 训练课程
// 上面目标区间色块（目标心率区间 + 当前心率），进度条，步骤计时和课程总时长，课程强度剖面，底部车速。
// 白底、近黑字。
// ride_state 没有训练课程：目标、步骤、步骤计时、课程总时长显示「--」，进度条只画底槽、不画当前位置▼，
// 剖面只画基线。目标色块没有目标时不高亮，用中性灰。心率、车速有数据。
// 圆屏适配：版面整体右移 10 px、上移 4 px，让屏幕中心对上圆心；底部蓝条两端由圆自然切掉。
// D41 后用户意见（以圆里排得舒服为准）：
// - 目标色块铺满圆顶到 y 120 的整块弓形（「额头」），不再是小矩形，文字位置不变。
// - 课程强度剖面横向拉到 y 323 处圆内弦（18..448）各收 8 px，进度条跟它同宽。
#include "bike.h"
#include "app.h"

#define BG      0xFFFFFF
#define INK     0x101418
#define BAND    0x7E8A94   // 没有目标：中性灰
#define TRACK   0xCFD5E4
#define STRIP   0x2B4988

#define SX0 85             // 屏幕左右（75..372 右移 10）
#define SX1 382
#define CX0 157            // 左列中心（步骤）
#define CX1 303            // 右列中心（训练课程）
#define PX0 26             // 剖面、进度条左右（y 323 处圆内弦 18..448 各收 8 px）
#define PX1 440
#define BAND_BOT 120       // 额头底边

enum { COLON_W = 12, DOT = 4, DOT_Y0 = 8, DOT_Y1 = 20 };   // 冒号：两个 4 px 方点，离数字顶 8 / 20 px
enum { DIGIT_TOP = 0 };          // font_bc_40 行框顶到数字顶（实测数字顶就在行框顶）

static lv_obj_t *s_hr, *s_speed, *s_unit;

static lv_obj_t *text(lv_obj_t *p, const lv_font_t *f, uint32_t c, int cx, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_TOP_MID, cx - UK_C, y);
    lv_label_set_text(l, t);
    return l;
}

// 计时：Barlow Condensed Bold 数字 + 两点冒号（字体没有「:」，冒号用方点画）。n 段数字，y 是数字顶
static void clock_row(lv_obj_t *p, int cx, int y, int n)
{
    lv_obj_t *r = lv_obj_create(p);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_align(r, LV_ALIGN_TOP_MID, cx - UK_C, y - DIGIT_TOP);
    int lh = lv_font_get_line_height(&font_bc_40);
    for (int i = 0; i < n; i++) {
        if (i) {
            lv_obj_t *c = lv_obj_create(r);
            lv_obj_remove_style_all(c);
            lv_obj_set_size(c, COLON_W, lh);
            uk_box(c, DOT, DOT, 0, INK, 0, LV_ALIGN_TOP_MID, 0, DIGIT_TOP + DOT_Y0);
            uk_box(c, DOT, DOT, 0, INK, 0, LV_ALIGN_TOP_MID, 0, DIGIT_TOP + DOT_Y1);
        }
        lv_label_set_text(uk_label(r, &font_bc_40, INK, LV_ALIGN_DEFAULT, 0, 0), "--");
    }
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);

    // 目标色块：目标区间 | 当前心率
    uk_box(p, UK_W, BAND_BOT, 0, BAND, 0, LV_ALIGN_TOP_LEFT, 0, 0);   // 额头：圆把上沿切成弧
    text(p, &font_cnb_16, 0xFFFFFF, 167, 55, "目标");
    text(p, &font_bc_40, 0xFFFFFF, 176, 79 - DIGIT_TOP, "--");
    text(p, &font_cnb_16, 0xFFFFFF, 319, 53, "心率");
    s_hr = text(p, &font_bc_40, 0xFFFFFF, 319, 79 - DIGIT_TOP, "--");

    // 课程进度条：没有课程，只画底槽
    uk_box(p, PX1 - PX0, 6, 0, TRACK, 0, LV_ALIGN_TOP_LEFT, PX0, 139);

    // 步骤计时 | 课程总时长
    text(p, &font_cnb_16, INK, CX0, 155, "步骤--/--");
    clock_row(p, CX0, 181, 2);
    text(p, &font_cnb_16, INK, CX1, 155, "训练课程");
    clock_row(p, CX1, 181, 3);

    // 课程强度剖面：没有课程，只画基线
    uk_box(p, PX1 - PX0, 2, 0, INK, 0, LV_ALIGN_TOP_LEFT, PX0, 323);

    // 车速
    text(p, &font_cnb_16, INK, 233, 338, "速度");
    s_speed = text(p, &font_rc_72, INK, 231, 356, "--");
    s_unit = uk_label(p, &font_cn_20, INK, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_label_set_text(s_unit, "kmh");

    // 底部蓝条
    uk_box(p, SX1 - SX0, 5, 0, STRIP, 0, LV_ALIGN_TOP_LEFT, SX0, 419);
}

static void update(const ride_state_t *s)
{
    uk_text(s_hr, s->has_hr ? "%d" : "--", s->hr_bpm);
    bk_kmh(s_speed, uk_speed_ok(s), s->speed_kmh);
    lv_obj_update_layout(s_speed);
    lv_obj_align_to(s_unit, s_speed, LV_ALIGN_OUT_RIGHT_BOTTOM, 7, 2);
}

const dial_t dial_bike_workout = {"workout", create, update, NULL, NULL, DIAL_MAIN};
