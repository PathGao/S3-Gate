// 汽车 · 红色夜间数字时钟：外圈红环，上方一排五天日期（今天在正中、最亮），中间点阵时间，
// 下方电量块（白底黑字百分数）和一条点状电量弧（亮点从左往右数，按 OBD 油量/电量）
#include <math.h>
#include "uk.h"
#include "app.h"
#include "sys.h"

#define C_RING   0xD80842
#define C_TEXT   0xFFFFFF
#define C_PILL   0xD2D2DA     // 两侧日期块比今天暗一些
#define C_DOT_ON 0xE8E8EE
#define C_DOT_OFF 0x5E5E64

enum {
    RING_R = 227, RING_W = 9,
    TIME_X = 0, TIME_Y = 227,  // 时间中心（466 画布 y）
    DATE_R = 139, DATE_STEP = 17,
    DOTS_R = 148, DOTS_LEN = 6, DOTS_W = 5, DOTS_START = 44, DOTS_SWEEP = 94, DOTS_N = 31,
};

static lv_obj_t *s_time, *s_dots, *s_date[5], *s_pct;
static int s_lit = -1;

static void scale(lv_obj_t *o, int k)
{
    lv_obj_set_style_transform_pivot_x(o, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(o, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(o, k, 0);
}

// 点状电量弧：DOTS_N+1 个径向短划，从左端（DOTS_START+DOTS_SWEEP）往右数，前 s_lit 个亮
static void dots_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    float cx = a.x1 + UK_C, cy = a.y1 + UK_C;
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.width = DOTS_W;
    for (int i = 0; i <= DOTS_N; i++) {
        float t = (DOTS_START + DOTS_SWEEP - (float)DOTS_SWEEP * i / DOTS_N) * 3.14159265f / 180.0f;
        float r0 = DOTS_R - DOTS_LEN / 2.0f, r1 = DOTS_R + DOTS_LEN / 2.0f;
        d.p1 = (lv_point_precise_t){cx + r0 * cosf(t), cy + r0 * sinf(t)};
        d.p2 = (lv_point_precise_t){cx + r1 * cosf(t), cy + r1 * sinf(t)};
        d.color = lv_color_hex(i < s_lit ? C_DOT_ON : C_DOT_OFF);
        lv_draw_line(lv_event_get_layer(e), &d);
    }
}

// 日期块：白底黑字的小圆角块，沿圆弧摆，跟着切线转
static lv_obj_t *date_pill(lv_obj_t *p, int i)
{
    bool today = i == 2;
    int w = today ? 30 : 25, h = today ? 21 : 18;
    float ang = 270 + (i - 2) * DATE_STEP;
    float t = ang * 3.14159265f / 180.0f;
    lv_obj_t *o = uk_box(p, w, h, 3, today ? C_TEXT : C_PILL, 0, LV_ALIGN_CENTER,
                         (int)lroundf(DATE_R * cosf(t)), (int)lroundf(DATE_R * sinf(t)));
    lv_obj_set_style_transform_pivot_x(o, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(o, lv_pct(50), 0);
    lv_obj_set_style_transform_rotation(o, (int)lroundf((ang - 270) * 10), 0);
    // 点阵字 2 px 一点；两侧的块小，字等比缩到 90%
    lv_obj_t *l = uk_label(o, &font_p5_16, 0x000000, LV_ALIGN_CENTER, 0, 0);
    if (!today) scale(l, 231);
    lv_label_set_text(l, "--");
    return l;
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, 0x000000, 0, LV_ALIGN_CENTER, 0, 0);
    uk_arc(p, RING_R, RING_W, 0, 360, C_RING, C_RING);

    for (int i = 0; i < 5; i++) s_date[i] = date_pill(p, i);

    // 时间：font_p6b_63（6×9 粗笔点阵，每点 7 px，冒号是两段竖条），不缩放
    s_time = uk_label(p, &font_p6b_63, C_TEXT, LV_ALIGN_CENTER, TIME_X, TIME_Y - UK_C);
    lv_label_set_text(s_time, "--:--");

    // 电量块：和日期块同样的白底黑字，写百分数（100 也放得下）
    lv_obj_t *pill = uk_box(p, 37, 18, 3, C_TEXT, 0, LV_ALIGN_TOP_LEFT, 211, 329);
    s_pct = uk_label(pill, &font_p5_16, 0x000000, LV_ALIGN_CENTER, 0, 0);
    lv_label_set_text(s_pct, "--");

    s_dots = lv_obj_create(p);
    lv_obj_remove_style_all(s_dots);
    lv_obj_set_size(s_dots, UK_W, UK_W);
    lv_obj_add_event_cb(s_dots, dots_draw, LV_EVENT_DRAW_MAIN, NULL);
}

static void update(const ride_state_t *s)
{
    struct tm t;
    bool ok = sys_clock(&t);
    if (ok) uk_text(s_time, "%02d:%02d", t.tm_hour, t.tm_min);
    else uk_text(s_time, "--:--");
    // 日期条：前两天、今天、后两天的「日」。没对过时或日期无效显示 --
    bool date_ok = sys_clock(&t) && t.tm_mday >= 1;
    for (int i = 0; i < 5; i++) {
        if (date_ok) {
            struct tm d = t;
            d.tm_mday += i - 2;
            d.tm_hour = 12;
            mktime(&d);
            uk_text(s_date[i], "%02d", d.tm_mday);
        } else {
            uk_text(s_date[i], "--");
        }
    }
    if (s->has_fuel) uk_text(s_pct, "%d", LV_CLAMP(0, s->fuel_pct, 100));
    else uk_text(s_pct, "--");
    int lit = s->has_fuel ? (LV_CLAMP(0, s->fuel_pct, 100) * (DOTS_N + 1) + 50) / 100 : 0;
    if (lit != s_lit) {
        s_lit = lit;
        lv_obj_invalidate(s_dots);
    }
}

const dial_t dial_car_digiclock = {"digiclock", create, update, NULL, NULL, DIAL_MAIN};
