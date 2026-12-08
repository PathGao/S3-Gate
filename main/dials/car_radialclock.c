// 汽车 · 径向数字指针时钟：1–12 沿半径排（字头朝外），空心胶囊时针分针，绿秒针，表心下方日期
#include <math.h>
#include "uk.h"
#include "app.h"
#include "sys.h"

#define C_FACE    0x08110E   // 表心圆（半径 150 以内）
#define C_BAND    0x091D16   // 数字所在的外圈带，比表心略亮略绿
#define C_BAND_MID 0x08170F
#define C_NUM     0xE4DADC
#define C_HAND    0xE8DCE0
#define C_SEC     0x28BC7C
#define C_CAP_IN  0x08120E

// 表盘数字：Orbitron 一类宽体（斜杠 0、方角圆转），用 S3GateWide-500 47（「6」34×34）
#define F_NUM     font_sw_47

enum {
    NUM_R = 186,
    // 分针：实心细杆到 STEM，之后是空心胶囊到尖
    MIN_LEN = 212, HOUR_LEN = 120, STEM = 34, STEM_W = 6,
    CAPS_W = 20, CAPS_LINE = 5,
    SEC_LEN = 226, SEC_TAIL = 43, SEC_W = 3,
    CAP_R = 10, CAP_IN_R = 5,
    DATE_Y = 316,
};

static lv_obj_t *s_face, *s_date;
static int s_h = -1, s_m = -1, s_s = -1;

static void line(lv_layer_t *layer, float x1, float y1, float x2, float y2, int w, uint32_t c)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1.x = lroundf(x1);
    d.p1.y = lroundf(y1);
    d.p2.x = lroundf(x2);
    d.p2.y = lroundf(y2);
    d.width = w;
    d.color = lv_color_hex(c);
    d.round_start = d.round_end = true;
    lv_draw_line(layer, &d);
}

static void disc(lv_layer_t *layer, float cx, float cy, int r, uint32_t c)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(c);
    d.radius = LV_RADIUS_CIRCLE;
    lv_area_t a = {lroundf(cx) - r, lroundf(cy) - r, lroundf(cx) + r, lroundf(cy) + r};
    lv_draw_rect(layer, &d, &a);
}

static void half_ring(lv_layer_t *layer, float x, float y, int r, int w, float from, uint32_t c)
{
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.color = lv_color_hex(c);
    d.width = w;
    d.center.x = lroundf(x);
    d.center.y = lroundf(y);
    d.radius = r;
    while (from < 0) from += 360;
    while (from >= 360) from -= 360;
    d.start_angle = from;
    d.end_angle = from + 180;
    lv_draw_arc(layer, &d);
}

// deg：0° 在 12 点，顺时针。细杆从表心到 STEM，之后是空心胶囊（外宽 CAPS_W，线宽 CAPS_LINE），里面透出底色
static void hand(lv_layer_t *layer, float cx, float cy, float deg, int len)
{
    float a = (deg - 90) * 3.14159265f / 180.0f;
    float dx = cosf(a), dy = sinf(a), nx = -dy, ny = dx;
    float r0 = STEM + CAPS_W / 2.0f, r1 = len - CAPS_W / 2.0f;   // 胶囊两端圆心
    float off = (CAPS_W - CAPS_LINE) / 2.0f;
    line(layer, cx, cy, cx + (STEM + 2) * dx, cy + (STEM + 2) * dy, STEM_W, C_HAND);
    for (int k = -1; k <= 1; k += 2)
        line(layer, cx + r0 * dx + k * off * nx, cy + r0 * dy + k * off * ny,
             cx + r1 * dx + k * off * nx, cy + r1 * dy + k * off * ny, CAPS_LINE, C_HAND);
    float ad = deg - 90;   // LVGL 角度
    half_ring(layer, cx + r1 * dx, cy + r1 * dy, CAPS_W / 2, CAPS_LINE, ad - 90, C_HAND);
    half_ring(layer, cx + r0 * dx, cy + r0 * dy, CAPS_W / 2, CAPS_LINE, ad + 90, C_HAND);
}

static void face_draw(lv_event_t *e)
{
    if (s_h < 0) return;
    lv_area_t b;
    lv_obj_get_coords(lv_event_get_target(e), &b);
    lv_layer_t *layer = lv_event_get_layer(e);
    float cx = b.x1 + UK_C, cy = b.y1 + UK_C;
    hand(layer, cx, cy, (s_h % 12) * 30 + s_m * 0.5f, HOUR_LEN);
    hand(layer, cx, cy, s_m * 6 + s_s * 0.1f, MIN_LEN);
    float a = (s_s * 6 - 90) * 3.14159265f / 180.0f;
    line(layer, cx - SEC_TAIL * cosf(a), cy - SEC_TAIL * sinf(a),
         cx + SEC_LEN * cosf(a), cy + SEC_LEN * sinf(a), SEC_W, C_SEC);
    disc(layer, cx, cy, CAP_R, C_SEC);
    disc(layer, cx, cy, CAP_IN_R, C_CAP_IN);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BAND, 0, LV_ALIGN_CENTER, 0, 0);
    // 外圈带到表心是 8 px 左右的过渡
    uk_dot(p, 155, C_BAND_MID, LV_ALIGN_CENTER, 0, 0);
    uk_dot(p, 150, C_FACE, LV_ALIGN_CENTER, 0, 0);

    // 数字沿半径排：字头朝外（转 i×30°）。只有 6 是正立的
    static const char *const num[] = {"12", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11"};
    for (int i = 0; i < 12; i++) {
        float a = (i * 30 - 90) * 3.14159265f / 180.0f;
        lv_obj_t *l = uk_label(p, &F_NUM, C_NUM, LV_ALIGN_CENTER,
                               (int)lroundf(NUM_R * cosf(a)), (int)lroundf(NUM_R * sinf(a)));
        lv_label_set_text(l, num[i]);
        lv_obj_set_style_transform_pivot_x(l, lv_pct(50), 0);
        lv_obj_set_style_transform_pivot_y(l, lv_pct(50), 0);
        lv_obj_set_style_transform_rotation(l, i == 6 ? 0 : i * 300, 0);
    }

    s_date = uk_label(p, &F_NUM, C_NUM, LV_ALIGN_CENTER, 2, DATE_Y - UK_C);
    lv_label_set_text(s_date, "--");
    // 日期比表盘数字小一号：等比 90%（字高 30，表盘数字 34）
    lv_obj_set_style_transform_pivot_x(s_date, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(s_date, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(s_date, 231, 0);

    s_face = lv_obj_create(p);
    lv_obj_remove_style_all(s_face);
    lv_obj_remove_flag(s_face, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_face, UK_W, UK_W);
    lv_obj_center(s_face);
    lv_obj_add_event_cb(s_face, face_draw, LV_EVENT_DRAW_MAIN, NULL);
}

static void update(const ride_state_t *s)
{
    (void)s;
    struct tm now = {0};
    int h = -1, m = -1, sec = -1;
    if (sys_clock(&now)) {
        h = now.tm_hour;
        m = now.tm_min;
        sec = now.tm_sec;
        uk_text(s_date, "%d", now.tm_mday);
    } else {
        uk_text(s_date, "--");
    }
    if (h == s_h && m == s_m && sec == s_s) return;
    s_h = h;
    s_m = m;
    s_s = sec;
    lv_obj_invalidate(s_face);
}

const dial_t dial_car_radialclock = {"radialclock", create, update, NULL, NULL, DIAL_MAIN};
