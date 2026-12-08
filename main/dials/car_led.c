// 汽车 · LED 分段弧带：整圈 -2..6 刻度（每格 36°，0 在 162°），白色细指针随转速（千转）
#include <math.h>
#include "uk.h"
#include "app.h"
static lv_obj_t *s_gear;

#define C_BG      0x251C1E
#define C_MAUVE   0xB985A0
#define C_STRIPE  0xF8E6F3
#define C_ORANGE  0xF8845A
#define C_HOT     0xFCFDFB
#define C_PINK    0xE38DAD
#define C_MAGENTA 0xEE70A0
#define C_LED     0xF2D484
#define C_LED_GAP 0x5E4C3C
#define C_WHITE   0xFFFBFD
#define C_LINE_L  0xE5B0A0
#define C_LINE_R  0xEDA8A2
#define C_LINE_GLOW 0x7A2E20
#define C_BOX     0xD8D0D2

enum { BAND_R = 195, BAND_W = 14, STRIPE_R = 181, STRIPE_W = 7, LBL_R = 158, UNIT = 36, ZERO = 162 };

static lv_obj_t *s_speed, *s_needle[5];
static DIAL_BSS lv_point_precise_t s_pts[5][2];

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, t);
    return l;
}

static void band(lv_obj_t *p, int r, int w, int start, int sweep, uint32_t c)
{
    lv_obj_t *a = uk_arc(p, r, w, start, sweep, c, c);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_INDICATOR);
}

static lv_obj_t *seg(lv_obj_t *p, int w, uint32_t c)
{
    lv_obj_t *l = lv_line_create(p);
    lv_obj_set_pos(l, 0, 0);
    lv_obj_set_size(l, UK_W, UK_W);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(c), 0);
    lv_obj_set_style_line_rounded(l, true, 0);
    return l;
}

static void seg_set(lv_obj_t *l, lv_point_precise_t *pt, float deg, float r0, float r1)
{
    float a = deg * 3.14159265f / 180.0f, c = cosf(a), s = sinf(a);
    pt[0] = (lv_point_precise_t){UK_C + r0 * c, UK_C + r0 * s};
    pt[1] = (lv_point_precise_t){UK_C + r1 * c, UK_C + r1 * s};
    lv_line_set_points(l, pt, 2);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);

    // LED 灯带：五圈细黄线
    band(p, 172, 22, 0, 360, C_LED_GAP);
    for (int i = 0; i < 6; i++) band(p, 172 - 4 * i, 2, 0, 360, C_LED);

    // 灯带在 -1 和 6 后一格处断开（底部 -2 段单独一节）
    static lv_point_precise_t gap[2][2];
    for (int i = 0; i < 2; i++) seg_set(seg(p, 2, C_BG), gap[i], i ? 126 : 54, 149, 173);

    // 外圈色带：常规段（粉紫外带 + 白内线），4–5 橙，5–6 亮白，6 以后粉、品红块
    band(p, BAND_R, BAND_W, 0, 360, C_MAUVE);
    band(p, STRIPE_R, STRIPE_W, 0, 360, C_STRIPE);
    band(p, BAND_R, BAND_W + STRIPE_W, ZERO + 4 * UNIT, UNIT, C_ORANGE);
    band(p, BAND_R, BAND_W + STRIPE_W, ZERO + 5 * UNIT, UNIT, C_HOT);
    band(p, BAND_R, BAND_W, 18, 10, C_PINK);
    band(p, BAND_R, BAND_W + STRIPE_W, 28, 20, C_MAGENTA);
    band(p, 184, 8, 35, 5, C_WHITE);

    // 刻度：半格短刻度，整格长刻度
    uk_ticks(p, 194, 90, 360, 20, 0, 12, 12, 2, 2, C_WHITE, C_WHITE, -1, 0);
    uk_ticks(p, 197, 90, 360, 10, 1, 20, 20, 3, 3, C_WHITE, C_WHITE, -1, 0);

    // 刻度数字压在灯带上，底下垫一块底色挖开灯带
    // 底部 -2、-1 比其余数字靠里约 6 px
    static const char *const num[] = {"-2", "-1", "0", "1", "2", "3", "4", "5", "6"};
    static const uint8_t lr[] = {LBL_R - 6, LBL_R - 6, LBL_R, LBL_R, LBL_R, LBL_R, LBL_R, LBL_R, LBL_R};
    for (int i = 0; i < 9; i++) {
        float a = (90 + UNIT * i) * 3.14159265f / 180.0f;
        int x = UK_C + (int)lroundf(lr[i] * cosf(a)), y = UK_C + (int)lroundf(lr[i] * sinf(a));
        for (int k = 0; k < 8; k++) {
            static const int8_t o[8][2] = {{-2, -2}, {0, -2}, {2, -2}, {-2, 0}, {2, 0}, {-2, 2}, {0, 2}, {2, 2}};
            text_at(p, &font_ox6_31, C_BG, x + o[k][0], y + o[k][1], num[i]);
        }
        text_at(p, &font_ox6_31, C_WHITE, x, y, num[i]);
    }

    // 车速、单位、分隔线
    s_speed = text_at(p, &font_ox5_64, C_WHITE, 234, 151, "--");
    text_at(p, &font_rcb_14, C_WHITE, 236, 186, "km/h");
    uk_box(p, 224, 2, 0, C_LINE_GLOW, 0, LV_ALIGN_TOP_LEFT, 122, 197);
    lv_obj_t *ln = uk_box(p, 224, 3, 0, C_LINE_L, 0, LV_ALIGN_TOP_LEFT, 122, 194);
    lv_obj_set_style_bg_grad_color(ln, lv_color_hex(C_LINE_R), 0);
    lv_obj_set_style_bg_grad_dir(ln, LV_GRAD_DIR_HOR, 0);
    static lv_point_precise_t el[2][2] = {{{122, 195}, {115, 202}}, {{345, 195}, {352, 202}}};
    for (int i = 0; i < 2; i++) {
        lv_obj_t *e = seg(p, 3, i ? C_LINE_R : C_LINE_L);
        lv_line_set_points(e, el[i], 2);
    }

    // 此处空着，不画「Beta」字样

    // 档位框：上横线 + 下方 U 形框
    uk_box(p, 39, 2, 0, C_BOX, 0, LV_ALIGN_TOP_LEFT, 214, 295);
    lv_obj_t *u = uk_box(p, 44, 24, 4, C_BG, C_BOX, LV_ALIGN_TOP_LEFT, 212, 326);
    lv_obj_set_style_border_width(u, 2, 0);
    lv_obj_set_style_border_side(u, LV_BORDER_SIDE_LEFT | LV_BORDER_SIDE_RIGHT | LV_BORDER_SIDE_BOTTOM, 0);
    s_gear = text_at(p, &font_mb_44, C_WHITE, 235, 322, "--");

    // 指针：外白内蓝，越往里越细
    static const int nw[] = {6, 5, 4, 3, 2};
    static const uint32_t nc[] = {0xFFFFFF, 0xF4FBFF, 0xC4D6F6, 0x9AAAE6, 0x5E67A8};
    for (int i = 0; i < 5; i++) s_needle[i] = seg(p, nw[i], nc[i]);
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
    // 车不支持转速（has_rpm 为假）时指针停在 0
    float v = s->obd_connected && s->has_rpm ? LV_CLAMP(0, s->rpm, 6500) / 1000.0f : 0;
    float deg = ZERO + v * UNIT;
    static const float rr[] = {192, 150, 100, 75, 55, 38};
    for (int i = 0; i < 5; i++) seg_set(s_needle[i], s_pts[i], deg, rr[i + 1], rr[i]);
}

const dial_t dial_car_led = {"led", create, update, NULL, NULL, DIAL_MAIN};
