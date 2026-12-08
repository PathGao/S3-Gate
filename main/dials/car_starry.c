// 汽车 · 星空蓝弧续航：左上半盖一层灰色渐变（沿 45° 斜线切开），右下半是星空，底部蓝弧，
// 顶部时间（两侧绿点、白点），温度、档位、大号车速、四轮胎压和车形图标、续航。
// 星空需要底图，先用星空的平均深蓝顶上。胎压没有数据，显示「--」；档位、续航没有数据时也是「--」，蓝弧照原样常亮。
// 温度是车内温度（估算，has_cabin）。
#include <math.h>
#include <time.h>
#include "uk.h"
#include "app.h"
#include "sys.h"
static lv_obj_t *s_gear, *s_range;

#define C_BG     0x0C1A2E
#define C_RING   0x3E3D3F
#define C_BLUE   0x078EFC
#define C_BLUE_GREY 0x7090F0
#define C_GREEN  0x57F09A
#define C_WHITE  0xFAFCFB
#define C_TEXT   0xF0F0F0
#define C_RED    0xE01C1C

enum {
    CUT = 473,          // 灰层的切边：x + y = CUT
    BAND = 6, NBAND = 42,   // 灰层渐变每条带宽、条数
    RING_R = 218, RING_W = 12,
    BLUE_R = 221, BLUE_W = 13,
};

static lv_obj_t *s_time, *s_speed, *s_cabin;

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, t);
    return l;
}

// 等比缩放只许 90%–110%
static lv_obj_t *scale_text(lv_obj_t *l, int scale)
{
    lv_obj_set_style_transform_pivot_x(l, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(l, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(l, LV_CLAMP(231, scale, 281), 0);
    return l;
}

static lv_obj_t *line(lv_obj_t *p, lv_point_precise_t *pt, int n, int w, uint32_t c, bool round)
{
    lv_obj_t *l = lv_line_create(p);
    lv_obj_set_pos(l, 0, 0);
    lv_obj_set_size(l, UK_W, UK_W);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(c), 0);
    lv_obj_set_style_line_rounded(l, round, 0);
    lv_line_set_points(l, pt, n);
    return l;
}

static lv_obj_t *band(lv_obj_t *p, int r, int w, int start, int sweep, uint32_t c, bool round)
{
    lv_obj_t *a = uk_arc(p, r, w, start, sweep, c, c);
    lv_obj_set_style_arc_rounded(a, round, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, round, LV_PART_INDICATOR);
    return a;
}

// 车形图标（俯视，四门打开），(cx, cy) 是车身中心
static void car_icon(lv_obj_t *p, int cx, int cy)
{
    lv_obj_t *body = uk_box(p, 35, 54, 14, C_BG, C_RED, LV_ALIGN_TOP_LEFT, cx - 17, cy - 27);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(body, 5, 0);
    static lv_point_precise_t pt[6][3];
    // 前后挡风：车身里两道短横弧
    static const int win[2][3][2] = {{{-9, -13}, {0, -16}, {9, -13}}, {{-9, 15}, {0, 18}, {9, 15}}};
    for (int i = 0; i < 2; i++) {
        for (int k = 0; k < 3; k++) pt[i][k] = (lv_point_precise_t){cx + win[i][k][0], cy + win[i][k][1]};
        line(p, pt[i], 3, 4, C_RED, true);
    }
    // 四扇打开的门：从车身侧面斜着向外
    static const int door[2][3][2] = {{{-16, -12}, {-24, -5}, {-27, 2}}, {{-16, 6}, {-23, 12}, {-26, 17}}};
    for (int i = 0; i < 4; i++) {
        int s = i < 2 ? 1 : -1;
        for (int k = 0; k < 3; k++)
            pt[2 + i][k] = (lv_point_precise_t){cx + s * door[i % 2][k][0], cy + door[i % 2][k][1]};
        line(p, pt[2 + i], 3, 5, C_RED, true);
    }
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    // 星空只铺到半径 222，外圈一道黑边（灰层盖在它上面）
    band(p, UK_C, UK_C - 222, 0, 360, 0x050404, false);

    // 左上灰层：平行于切边的一条条粗线（相邻两条重叠 1 px，免得出缝），离切边越远越暗
    static lv_point_precise_t gp[NBAND][2];
    for (int i = 0; i < NBAND; i++) {
        float d = BAND * (i + 0.5f);
        int v = LV_MAX(0x12, (int)lroundf(0x72 - 0.44f * d));
        float m = CUT - d * 1.41421356f;   // 这条带中线：x + y = m
        float x0 = LV_MAX(0.0f, m - UK_W), x1 = LV_MIN((float)UK_W, m);
        gp[i][0] = (lv_point_precise_t){x0, m - x0};
        gp[i][1] = (lv_point_precise_t){x1, m - x1};
        line(p, gp[i], 2, BAND + 1, (uint32_t)(v << 16 | (v - 2) << 8 | (v - 1)), false);
    }

    // 底部蓝弧（续航，照原样常亮）。左端 134° 以后伸进灰层，照片里被盖得发白
    band(p, BLUE_R, BLUE_W, 132, 8, C_BLUE_GREY, true);
    band(p, BLUE_R, BLUE_W, 40, 94, C_BLUE, true);
    band(p, BLUE_R, BLUE_W, 128, 6, C_BLUE, false);

    // 灰环：左段从 165° 到绿点，右段从切边到 12°（灰层亮的地方照片里看不见环）
    band(p, RING_R, RING_W, 165, 94, C_RING, false);
    band(p, RING_R, RING_W, 316, 56, C_RING, false);

    // 时间和两侧小点
    uk_dot(p, 6, C_GREEN, LV_ALIGN_CENTER, 196 - UK_C, 27 - UK_C);
    uk_dot(p, 5, C_WHITE, LV_ALIGN_CENTER, 269 - UK_C, 26 - UK_C);
    s_time = scale_text(text_at(p, &font_cn_24, C_TEXT, 234, 32, "--:--"), 236);

    // 车内温度、档位
    s_cabin = scale_text(text_at(p, &font_cn_24, C_TEXT, 156, 91, "--°C"), 236);
    s_gear = text_at(p, &font_num_64, C_WHITE, 234, 93, "--");

    // 车速
    s_speed = scale_text(text_at(p, &font_num_150, C_WHITE, 232, 214, "--"), 269);

    // 胎压：没有数据
    static const int tp[4][2] = {{188, 344}, {188, 376}, {275, 344}, {275, 376}};
    for (int i = 0; i < 4; i++) scale_text(text_at(p, &font_cnb_24, C_TEXT, tp[i][0], tp[i][1], "--"), 231);
    car_icon(p, 232, 361);

    // 续航
    s_range = scale_text(text_at(p, &font_cnb_24, C_TEXT, 232, 417, "--km"), 236);
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    // 续航 km，没有数据「--km」
    if (s->range_km >= 0) uk_text(s_range, "%dkm", s->range_km);
    else uk_text(s_range, "--km");
    // 车内温度：板上 IMU 片上温度减偏移的估算值（设置键 ctof），没有时「--」
    if (s->has_cabin) uk_text(s_cabin, "%d°C", s->cabin_c);
    else uk_text(s_cabin, "--°C");
    struct tm now;
    if (sys_clock(&now)) uk_text(s_time, "%d:%02d", now.tm_hour, now.tm_min);
    else uk_text(s_time, "--:--");
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
}

const dial_t dial_car_starry = {"starry", create, update, NULL, NULL, DIAL_MAIN};
