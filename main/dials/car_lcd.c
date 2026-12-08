// 汽车 · 复古 LCD：转速格栅、点阵车速、档位/转速/水温数据卡、像素小车。
// 两套配色，点一下屏幕切换：0 = 淡黄字，1 = 黄字（数据卡数字更黄，车道虚线灰白）。
// 电瓶电压低于 12 V 时底部胶囊变「电压异常」红框（两套配色都是）。
#include "uk.h"
#include "app.h"
#include <math.h>
static lv_obj_t *s_gear;

#define LCD_BG    0x050C0F
#define LCD_WHITE 0xCCDCDC
#define LCD_GHOST 0x102528
#define LCD_YEL   0xD8D6A6
#define LCD_TEAL  0x65CFBF
#define LCD_TRACK 0x173A33
// 小号中文笔画细，缩放后发暗，原色要亮一档。
#define LCD_LABEL 0x7BEEDE
// 电压异常胶囊：粉红框、橙粉字
#define WARN_BORDER 0xA6606F
#define WARN_TXT    0xEDA47E
#define WARN_BATT   0xCB7675
#define WARN_BG     0x14060A

typedef struct {
    uint32_t yel;    // 数据卡数字、转速格栅的黄区
    uint32_t lane;   // 车道虚线
} pal_t;

static const pal_t PAL[2] = {
    {LCD_YEL, 0x5FA095},
    {0xDCDC84, 0x8CA09E},
};

static int s_pal;
static lv_obj_t *s_root;
static DIAL_BSS ride_state_t s_last;

// 文字只做等比缩放，范围限定在 90%–110%。
enum { SCALE_90 = 231, SCALE_110 = 281 };

// 刻度沿弧排布，底部留给数据框和车道。
static const lv_point_t rpm_points[] = {
    {69, 270}, {64, 232}, {69, 195}, {80, 158}, {99, 126}, {124, 99},
    {153, 78}, {187, 65}, {221, 60}, {257, 60}, {290, 69}, {322, 85},
    {350, 107}, {373, 134}, {389, 166}, {404, 200}, {408, 236}, {405, 272},
};
// 5438 rpm 亮 12 段，满量程须在 7530–8157 之间。
enum { RPM_SEGMENTS = sizeof rpm_points / sizeof rpm_points[0], RPM_LIMIT = 8000 };

static lv_obj_t *s_segment[RPM_SEGMENTS];
static lv_obj_t *s_speed, *s_ghost, *s_rpm, *s_temp, *s_state, *s_dot, *s_volt, *s_batt, *s_pill;
enum { THR_SEGMENTS = 6 };
static lv_obj_t *s_thr_seg[THR_SEGMENTS], *s_thr;   // 油门六格、读数

static lv_obj_t *box(lv_obj_t *p, int x, int y, int w, int h, int radius, uint32_t color, uint32_t border)
{
    return uk_box(p, w, h, radius, color, border, LV_ALIGN_TOP_LEFT, x, y);
}

static lv_obj_t *label(lv_obj_t *p, const lv_font_t *font, uint32_t color, int x, int y, const char *text)
{
    lv_obj_t *obj = uk_label(p, font, color, LV_ALIGN_TOP_MID, x - UK_C, y);
    lv_label_set_text(obj, text);
    return obj;
}

// 以顶边中点为轴等比缩放，字顶位置不变。
static lv_obj_t *scaled(lv_obj_t *obj, int scale)
{
    lv_obj_set_style_transform_pivot_x(obj, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(obj, scale, 0);
    return obj;
}

// 像素小车和尾焰，坐标是 466 画布上的绝对位置（逐行定位）。
#define CAR_X 150
#define CAR_Y 318
static void car_draw(lv_event_t *e)
{
    static const struct { int16_t x, y, w, h; uint32_t c; } parts[] = {
        {155, 327, 18, 3, 0x88C8B9}, {173, 337, 24, 4, 0x7ABBAE}, {179, 348, 17, 3, 0x87C3B8},  // 速度线
        {238, 325, 37, 8, 0xC6DCD6}, {246, 323, 21, 2, 0xD2D5D6}, {244, 328, 25, 4, 0x1F6560},  // 车顶和车窗
        {220, 333, 77, 4, 0xD2D5D6}, {215, 337, 83, 4, 0xD2D5D6}, {215, 341, 82, 5, 0xD2D5D6},
        {213, 346, 80, 3, 0xD2D5D6}, {236, 349, 18, 1, 0x558677},                              // 车身
        {198, 334, 5, 3, 0xC4C69C}, {197, 337, 18, 4, 0xD6D8BC}, {196, 341, 19, 5, 0xD6D8BC},
        {200, 346, 13, 3, 0xCBBD64},                                                           // 尾焰
        {223, 351, 6, 6, 0xD6E4DE}, {231, 351, 6, 6, 0xD6E4DE},
        {270, 351, 6, 6, 0xD6E4DE}, {278, 351, 6, 6, 0xD6E4DE},                              // 车轮
    };
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t bounds;
    lv_obj_get_coords(lv_event_get_target(e), &bounds);
    lv_draw_rect_dsc_t rect;
    lv_draw_rect_dsc_init(&rect);
    for (unsigned i = 0; i < sizeof parts / sizeof parts[0]; i++) {
        rect.bg_color = lv_color_hex(parts[i].c);
        int x = bounds.x1 + parts[i].x - CAR_X, y = bounds.y1 + parts[i].y - CAR_Y;
        lv_area_t area = {x, y, x + parts[i].w - 1, y + parts[i].h - 1};
        lv_draw_rect(layer, &rect, &area);
    }
}

static void build(lv_obj_t *p)
{
    const pal_t *P = &PAL[s_pal];
    s_root = p;
    lv_obj_set_style_bg_color(p, lv_color_hex(LCD_BG), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    for (int i = 0; i < RPM_SEGMENTS; i++) {
        int x = rpm_points[i].x;
        int y = rpm_points[i].y;
        s_segment[i] = box(p, x - 7, y - 13, 15, 27, 0, LCD_TRACK, 0);
        lv_obj_set_style_transform_pivot_x(s_segment[i], 7, 0);
        lv_obj_set_style_transform_pivot_y(s_segment[i], 13, 0);
        float angle = atan2f((float)y - 232, (float)x - 235);
        lv_obj_set_style_transform_rotation(s_segment[i], lroundf(angle * (1800.0f / 3.14159265f)) + 900, 0);
    }

    // 油门开度（PID 0x11）：六格按开度从左往右亮（数据卡黄），右边读数；没有数据六格全暗、读数「--%」
    scaled(label(p, &font_cnb_14, LCD_LABEL, 188, 93, "油门"), SCALE_90);
    for (int i = 0; i < THR_SEGMENTS; i++) s_thr_seg[i] = box(p, 205 + 9 * i, 99, 7, 6, 1, LCD_TRACK, 0);
    // 读数左边缘固定在「--%」居中于 x=276 时的位置（缩到 90% 后），数字变宽只往右长，不压到格子
    lv_point_t dz;
    lv_text_get_size(&dz, "--%", &font_mb_20, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    s_thr = uk_label(p, &font_mb_20, 0xB0DED4, LV_ALIGN_TOP_LEFT, 276 - dz.x * SCALE_90 / 512, 97);
    lv_label_set_text(s_thr, "--%");
    lv_obj_set_style_transform_pivot_x(s_thr, 0, 0);
    lv_obj_set_style_transform_scale(s_thr, SCALE_90, 0);

    // 三位车速按 90% 排版仍离两侧刻度至少 2 px。
    // 5×7 点阵字，行高 = 字高，y 就是字顶。
    s_ghost = label(p, &font_p5_88, LCD_GHOST, 241, 118, "88");
    s_speed = label(p, &font_p5_88, LCD_WHITE, 241, 118, "");
    scaled(label(p, &font_mb_20, LCD_TEAL, 239, 201, "KM/H"), SCALE_90);

    lv_obj_t *frame = box(p, 92, 230, 294, 77, 10, LCD_BG, 0x40796D);
    lv_obj_set_style_border_width(frame, 3, 0);
    box(p, 150, 242, 2, 53, 0, 0x284A40, 0);
    box(p, 278, 242, 2, 53, 0, 0x284A40, 0);

    s_gear = label(p, &font_mb_28, P->yel, 126, 244, "--");
    s_rpm = label(p, &font_p4_40, P->yel, 218, 242, "");
    s_temp = label(p, &font_p4_40, P->yel, 333, 242, "");

    scaled(label(p, &font_cnb_14, LCD_LABEL, 125, 285, "档位"), SCALE_110);
    scaled(label(p, &font_mb_20, 0x8CE0D2, 214, 286, "RPM"), SCALE_90);
    scaled(label(p, &font_cnb_14, LCD_LABEL, 331, 286, "水温"), SCALE_110);

    lv_obj_t *car = box(p, CAR_X, CAR_Y, 150, 42, 0, LCD_BG, 0);
    lv_obj_set_style_bg_opa(car, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(car, car_draw, LV_EVENT_DRAW_MAIN, NULL);
    // 车道虚线略向右上抬。
    static const int16_t lane_x[] = {82, 127, 172, 217, 257, 298}, lane_y[] = {368, 368, 367, 366, 366, 365};
    for (int i = 0; i < 6; i++) box(p, lane_x[i], lane_y[i], 25, 4, 1, P->lane, 0);

    s_pill = box(p, 148, 394, 188, 36, 17, 0x060C15, 0x263940);
    box(p, 241, 405, 2, 15, 0, 0x263940, 0);
    s_dot = uk_dot(p, 3, LCD_TEAL, LV_ALIGN_TOP_LEFT, 162, 411);
    s_state = label(p, &font_cnb_16, 0xB0D7D6, 206, 403, "");

    // 电池（公共画法），电量按电瓶电压
    s_batt = uk_batt(p, UK_BATT_LINE, 20, 13, 0x7AC7A4, UK_BATT_NO_DIM);
    lv_obj_align(s_batt, LV_ALIGN_TOP_LEFT, 248, 407);
    // 左对齐贴着电池，以左缘为轴缩到 90%。
    s_volt = uk_label(p, &font_mb_20, 0xC7CFD2, LV_ALIGN_TOP_LEFT, 271, 403);
    lv_obj_set_style_transform_pivot_y(s_volt, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(s_volt, SCALE_90, 0);
}

static void create(lv_obj_t *p)
{
    build(p);
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    s_last = *s;
    // OBD 各项按自己的 has_ 标志显示：车不支持的那项「--」，格栅不亮
    bool obd = s->obd_connected;
    bool has_rpm = obd && s->has_rpm, has_bv = obd && s->has_batt_v;
    uk_batt_set(s_batt, uk_batt_pct_12v(has_bv, s->batt_v));
    bool speed_ok = uk_speed_ok(s);
    int speed = speed_ok ? uk_speed(s) : 0;
    const char *ghost = !speed_ok ? "88" : speed < 10 ? "8" : speed < 100 ? "88" : "888";
    uk_text(s_ghost, "%s", ghost);
    uk_text(s_speed, speed_ok ? "%d" : "--", speed);

    int rpm = LV_CLAMP(0, s->rpm, RPM_LIMIT);
    int lit = has_rpm ? rpm * RPM_SEGMENTS / RPM_LIMIT : 0;
    for (int i = 0; i < RPM_SEGMENTS; i++) {
        uk_bg(s_segment[i], i >= lit ? LCD_TRACK : i < 10 ? LCD_WHITE : PAL[s_pal].yel);
    }

    // 中栏只排得下四位，右栏最多三位加度号。
    if (has_rpm) uk_text(s_rpm, "%d", LV_CLAMP(0, s->rpm, 9999));
    else uk_text(s_rpm, "--");
    if (obd && s->has_coolant) uk_text(s_temp, "%d°", LV_CLAMP(-99, s->coolant_c, 999));
    else uk_text(s_temp, "--");
    if (has_bv) uk_text(s_volt, "%.1fV", s->batt_v);
    else uk_text(s_volt, "--");
    // 油门：四舍五入到格，有开度至少亮一格
    bool thr = obd && s->has_throttle;
    int tp = thr ? LV_CLAMP(0, s->throttle_pct, 100) : 0;
    int tlit = tp > 0 ? LV_MAX(1, (tp * THR_SEGMENTS + 50) / 100) : 0;
    for (int i = 0; i < THR_SEGMENTS; i++) uk_bg(s_thr_seg[i], i < tlit ? PAL[s_pal].yel : LCD_TRACK);
    if (thr) uk_text(s_thr, "%d%%", tp);
    else uk_text(s_thr, "--%%");
    // 电瓶电压低于 12 V：胶囊换成「电压异常」红框（和 car_black 一致）
    bool bad = has_bv && s->batt_v < 12.0f;
    uk_text(s_state, !obd ? "未连接" : bad ? "电压异常" : "实时");
    uk_bg(s_dot, bad ? WARN_TXT : obd ? 0xA3D8D1 : LCD_TRACK);
    uk_color(s_state, bad ? WARN_TXT : 0xB0D7D6);
    uk_color(s_volt, bad ? WARN_TXT : 0xC7CFD2);
    uk_bg(s_pill, bad ? WARN_BG : 0x060C15);
    lv_obj_set_style_border_color(s_pill, lv_color_hex(bad ? WARN_BORDER : 0x263940), 0);
    uk_batt_color(s_batt, bad ? WARN_BATT : 0x7AC7A4, UK_BATT_NO_DIM);
}

static void tap(int x, int y)
{
    (void)x;
    (void)y;
    s_pal = (s_pal + 1) % 2;
    lv_obj_clean(s_root);
    build(s_root);
    update(&s_last);
}

const dial_t dial_car_lcd = {"lcd", create, update, NULL, tap, DIAL_MAIN, &s_pal, 2};
