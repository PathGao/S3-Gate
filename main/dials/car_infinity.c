// 汽车 · 无限环：斜放的胶囊外框，两端黑圆里放电量和续航，中间灰色腰身；四角读数，指针时钟压在上面。
// 两套配色，点一下屏幕切换：0 = 绿框粉字，1 = 橙黄框白字。
#include <math.h>
#include "uk.h"
#include "app.h"
#include "sys.h"

// 读数字体：Rajdhani Bold（读数 36 字高 23，标签 28 字高 18）
#define F_VAL   font_rjb_36
#define F_LBL   font_rjb_28
#define F_TOP   font_cn_24

typedef struct {
    uint32_t bg, ring, halo, fill, text, hand, sec, dot_big, dot_small, top;
    int ring_w;
    bool show_top;     // 12 点下面的暗色两位数（分钟），只有绿色那套有
} pal_t;

static const pal_t PALS[2] = {
    {0x030104, 0x22FE62, 0x0A4A1E, 0x6A4863, 0xEABEE4, 0xE8BCE2, 0xD81C48, 0xC8C2C8, 0x5A585C, 0x3C383E,
     10, true},
    {0x000000, 0xEEC05A, 0x3A2A10, 0x464341, 0xFAFAF4, 0xF8F8F4, 0xE0284C, 0xF6F6F8, 0x707072, 0x3C3C3E,
     7, false},
};

enum {
    CAP_CX = 234, CAP_CY = 232,
    CAP_HALF = 84,            // 胶囊两端圆心离中心的距离（沿轴）
    CAP_R_OUT = 73,
    DOT_R = 187,
    HOUR_LEN = 89, HOUR_TAIL = 23, HOUR_W = 9,
    MIN_LEN = 118, MIN_TAIL = 21, MIN_W = 7,
    SEC_LEN = 173, SEC_TAIL = 22, SEC_W = 3,
    HUB_R = 6,
};
#define CAP_ANGLE (-28.5f)

static int s_pal;
static lv_obj_t *s_root, *s_hands;
static lv_obj_t *s_temp, *s_batt, *s_range, *s_time, *s_day, *s_top;
static int s_h = -1, s_m = -1, s_s = -1;
static DIAL_BSS ride_state_t s_last;

#define P (&PALS[s_pal])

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

static void deco_draw(lv_event_t *e)
{
    lv_area_t b;
    lv_obj_get_coords(lv_event_get_target(e), &b);
    lv_layer_t *layer = lv_event_get_layer(e);
    float ox = b.x1, oy = b.y1;

    // 60 个点：整 5 分钟大白点，其余小灰点
    for (int i = 0; i < 60; i++) {
        float a = (i * 6 - 90) * 3.14159265f / 180.0f;
        float x = ox + UK_C + DOT_R * cosf(a), y = oy + UK_C + DOT_R * sinf(a);
        if (i % 5 == 0) disc(layer, x, y, 3, P->dot_big);
        else disc(layer, x, y, 1, P->dot_small);
    }

    // 胶囊：粗圆头线就是胶囊。外框色 → 腰身灰 → 两端黑圆
    float a = CAP_ANGLE * 3.14159265f / 180.0f;
    float ux = cosf(a), uy = sinf(a);
    float cx = ox + CAP_CX, cy = oy + CAP_CY;
    float x1 = cx - CAP_HALF * ux, y1 = cy - CAP_HALF * uy, x2 = cx + CAP_HALF * ux, y2 = cy + CAP_HALF * uy;
    line(layer, x1, y1, x2, y2, 2 * CAP_R_OUT + 4, P->halo);
    line(layer, x1, y1, x2, y2, 2 * CAP_R_OUT, P->ring);
    line(layer, x1, y1, x2, y2, 2 * (CAP_R_OUT - P->ring_w), P->fill);
    disc(layer, x1, y1, CAP_R_OUT - P->ring_w, P->bg);
    disc(layer, x2, y2, CAP_R_OUT - P->ring_w, P->bg);
}

static void hand(lv_layer_t *layer, float cx, float cy, float deg, int len, int tail, int w, uint32_t c)
{
    float a = (deg - 90) * 3.14159265f / 180.0f;
    float dx = cosf(a), dy = sinf(a);
    line(layer, cx - tail * dx, cy - tail * dy, cx + len * dx, cy + len * dy, w, c);
}

static void hands_draw(lv_event_t *e)
{
    if (s_h < 0) return;
    lv_area_t b;
    lv_obj_get_coords(lv_event_get_target(e), &b);
    lv_layer_t *layer = lv_event_get_layer(e);
    float cx = b.x1 + UK_C + 1, cy = b.y1 + UK_C - 3;   // 表心在胶囊中心左上一点
    hand(layer, cx, cy, (s_h % 12) * 30 + s_m * 0.5f, HOUR_LEN, HOUR_TAIL, HOUR_W, P->hand);
    hand(layer, cx, cy, s_m * 6 + s_s * 0.1f, MIN_LEN, MIN_TAIL, MIN_W, P->hand);
    hand(layer, cx, cy, s_s * 6, SEC_LEN, SEC_TAIL, SEC_W, P->sec);
    disc(layer, cx, cy, HUB_R, P->sec);
}

static lv_obj_t *canvas_obj(lv_obj_t *p, lv_event_cb_t cb)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, UK_W, UK_W);
    lv_obj_center(o);
    lv_obj_add_event_cb(o, cb, LV_EVENT_DRAW_MAIN, NULL);
    return o;
}

// 一行文字：x 是左边、中线或右边（看 align），y 是行框顶边
static lv_obj_t *text(lv_obj_t *p, const lv_font_t *f, uint32_t c, lv_text_align_t align, int x, int y)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(c), 0);
    lv_obj_set_style_text_align(l, align, 0);
    lv_obj_set_width(l, 160);
    int left = align == LV_TEXT_ALIGN_LEFT ? x : align == LV_TEXT_ALIGN_RIGHT ? x - 160 : x - 80;
    lv_obj_set_pos(l, left, y);
    lv_label_set_text(l, "");
    return l;
}

static void build(lv_obj_t *p)
{
    s_root = p;
    uk_box(p, UK_W, UK_W, 0, P->bg, 0, LV_ALIGN_CENTER, 0, 0);
    canvas_obj(p, deco_draw);

    s_top = text(p, &F_TOP, P->top, LV_TEXT_ALIGN_CENTER, 232, 66);
    lv_obj_set_style_text_letter_space(s_top, 14, 0);
    // 目标字高 20，font_cn_24 字高 17：等比放大到 110%
    lv_obj_set_style_transform_pivot_x(s_top, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(s_top, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(s_top, 281, 0);
    uk_show(s_top, P->show_top);

    s_temp = text(p, &F_VAL, P->text, LV_TEXT_ALIGN_LEFT, 113, 121);
    lv_label_set_text(text(p, &F_LBL, P->text, LV_TEXT_ALIGN_LEFT, 113, 153), "TEMP");
    s_batt = text(p, &F_VAL, P->text, LV_TEXT_ALIGN_CENTER, 309, 162);
    lv_label_set_text(text(p, &F_LBL, P->text, LV_TEXT_ALIGN_CENTER, 309, 196), "BATT");
    s_range = text(p, &F_VAL, P->text, LV_TEXT_ALIGN_CENTER, 160, 245);
    lv_label_set_text(text(p, &F_LBL, P->text, LV_TEXT_ALIGN_CENTER, 160, 279), "RANGE");
    s_time = text(p, &F_VAL, P->text, LV_TEXT_ALIGN_RIGHT, 360, 295);
    s_day = text(p, &F_LBL, P->text, LV_TEXT_ALIGN_RIGHT, 361, 328);

    s_hands = canvas_obj(p, hands_draw);
    s_h = s_m = s_s = -1;
}

static void create(lv_obj_t *p)
{
    build(p);
}

static void update(const ride_state_t *s)
{
    // 续航 km，没有数据「--km」
    if (s->range_km >= 0) uk_text(s_range, "%dkm", s->range_km);
    else uk_text(s_range, "--km");
    s_last = *s;
    // 车内温度（估算）
    int cabin = 0;
    if (ride_cabin_c(s, &cabin)) uk_text(s_temp, "%d°C", cabin);
    else uk_text(s_temp, "--°C");
    if (s->obd_connected && s->has_fuel) uk_text(s_batt, "%d%%", LV_CLAMP(0, s->fuel_pct, 100));
    else uk_text(s_batt, "--%%");

    struct tm now = {0};
    int h = -1, m = -1, sec = -1;
    if (sys_clock(&now)) {
        static const char *const wd[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
        h = now.tm_hour;
        m = now.tm_min;
        sec = now.tm_sec;
        uk_text(s_time, "%02d:%02d", h, m);
        uk_text(s_day, "%s", wd[(now.tm_wday % 7 + 7) % 7]);
        uk_text(s_top, "%02d", m);
    } else {
        uk_text(s_time, "--:--");
        uk_text(s_day, "--");
        uk_text(s_top, "--");
    }
    if (h == s_h && m == s_m && sec == s_s) return;
    s_h = h;
    s_m = m;
    s_s = sec;
    lv_obj_invalidate(s_hands);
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

const dial_t dial_car_infinity = {"infinity", create, update, NULL, tap, DIAL_MAIN, &s_pal, 2};
