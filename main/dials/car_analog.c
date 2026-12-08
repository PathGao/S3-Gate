// 汽车 · 极简模拟时钟：黑底，只标 12/3/6/9，其余八个整点一根短刻度；白色时针、分针，红秒针带短尾，红色空心轴帽。
#include <math.h>
#include "uk.h"
#include "app.h"
#include "sys.h"

#define C_NUM   0xA09A9D
#define C_TICK  0x6A6A6A
#define C_HAND  0xB8A6AE
#define C_RED   0x7E2A34
#define C_HUB   0x9A1A1A

enum {
    NUM_R = 194,
    TICK_R = 211, TICK_LEN = 12, TICK_W = 3,
    HOUR_LEN = 109, MIN_LEN = 146, SEC_LEN = 158, SEC_TAIL = 29,
    HOUR_W = 6, MIN_W = 5, SEC_W = 3,
    HUB_R = 12, HUB_HOLE = 5,
};

static lv_obj_t *s_hour, *s_min, *s_sec, *s_none;
static DIAL_BSS lv_point_precise_t s_pts[3][2];

static lv_obj_t *hand(lv_obj_t *p, int i, int w, uint32_t c)
{
    lv_obj_t *l = lv_line_create(p);
    lv_obj_set_pos(l, 0, 0);
    lv_obj_set_size(l, UK_W, UK_W);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(c), 0);
    lv_obj_set_style_line_rounded(l, true, 0);
    s_pts[i][0] = s_pts[i][1] = (lv_point_precise_t){UK_C, UK_C};
    lv_line_set_points(l, s_pts[i], 2);
    return l;
}

// deg：从 12 点顺时针的角度。from 是轴心另一侧的尾长（负数）或 0
static void hand_set(lv_obj_t *l, int i, float deg, int from, int len)
{
    float a = (deg - 90) * 3.14159265f / 180.0f, c = cosf(a), s = sinf(a);
    s_pts[i][0] = (lv_point_precise_t){UK_C + from * c, UK_C + from * s};
    s_pts[i][1] = (lv_point_precise_t){UK_C + len * c, UK_C + len * s};
    lv_line_set_points(l, s_pts[i], 2);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, 0x000000, 0, LV_ALIGN_CENTER, 0, 0);

    // 12/3/6/9 四个数字，其余整点一根径向短刻度
    static const char *const num[] = {"12", "3", "6", "9"};
    for (int h = 0; h < 12; h++) {
        float a = (h * 30 - 90) * 3.14159265f / 180.0f;
        if (h % 3 == 0) {
            lv_obj_t *l = uk_label(p, &font_cnb_32, C_NUM, LV_ALIGN_CENTER,
                                   (int)lroundf(NUM_R * cosf(a)), (int)lroundf(NUM_R * sinf(a)));
            lv_label_set_text(l, num[h / 3]);
        }
    }
    // 每个象限两根：1–2、4–5、7–8、10–11 点
    for (int q = 0; q < 4; q++)
        uk_ticks(p, TICK_R, -60 + q * 90, 30, 1, 0, TICK_LEN, TICK_LEN, TICK_W, TICK_W, C_TICK, C_TICK, -1, 0);

    s_hour = hand(p, 0, HOUR_W, C_HAND);
    s_min = hand(p, 1, MIN_W, C_HAND);
    s_sec = hand(p, 2, SEC_W, C_RED);
    // 轴帽：红色圆环，中间黑孔
    uk_dot(p, HUB_R, C_HUB, LV_ALIGN_CENTER, 0, 0);
    uk_dot(p, HUB_HOLE, 0x000000, LV_ALIGN_CENTER, 0, 0);

    s_none = uk_label(p, &font_cn_32, C_NUM, LV_ALIGN_CENTER, 0, 60);
    lv_label_set_text(s_none, "--");
}

static void update(const ride_state_t *s)
{
    (void)s;
    struct tm t;
    bool ok = sys_clock(&t);
    uk_show(s_hour, ok);
    uk_show(s_min, ok);
    uk_show(s_sec, ok);
    uk_show(s_none, !ok);
    if (!ok) return;
    float sec = t.tm_sec, min = t.tm_min + sec / 60.0f, hour = t.tm_hour % 12 + min / 60.0f;
    hand_set(s_hour, 0, hour * 30, 0, HOUR_LEN);
    hand_set(s_min, 1, min * 6, 0, MIN_LEN);
    hand_set(s_sec, 2, sec * 6, -SEC_TAIL, SEC_LEN);
}

const dial_t dial_car_analog = {"analog", create, update, NULL, NULL, DIAL_MAIN};
