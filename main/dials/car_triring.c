// 汽车 · 三圆环。两套配色，点一下屏幕切换：0 = 深色，1 = 浅色（白底）。
#include "uk.h"
#include "app.h"
#include <math.h>
static lv_obj_t *s_gear;

#define C_BG       0x0A1318
#define C_PANEL    0x0C2442
#define C_WHITE    0xF6F7FF
#define C_GREEN    0x74F8BC
#define C_CYAN     0x8CECF7
#define C_RPM      0xA2F3FC
#define C_RED      0xC2285E
#define C_LINE     0x385780
#define C_CAPTION  0xDDE8F5
#define RING_R     214

typedef struct {
    uint32_t bg, seam, panel, panel_grad, panel_border, glow;
    uint32_t green, cyan, white, thin, tick, tick_last, inner, outer, red;
    uint32_t side, halo[4], title, sub, speed, unit, line, value, rpm, caption;
    uint32_t pill, pill_border, live, batt_bg, volt;
    int dot_angle;                   // 绿弧上的圆点：0 在 202° 白圈绿芯，1 在绿弧下端实心绿点
} pal_t;

static const pal_t PAL[2] = {
    {C_BG, 0x0A1E30, C_PANEL, 0x13263A, 0x2D5272, 0x4064A8,
     C_GREEN, C_CYAN, C_WHITE, 0xC9D0DD, 0x8EA6CA, 0xD96F97, 0x9CF3FC, 0xA4E8F9, C_RED,
     C_WHITE, {0x8DBBCF, 0x2E677E, 0x58BFA1, C_GREEN}, C_GREEN, C_WHITE, C_WHITE, C_CAPTION, C_LINE, C_WHITE, C_RPM, C_CAPTION,
     0x132936, 0x2E4858, C_WHITE, 0x1F5A3A, C_WHITE, 202},
    // 13：白底，外圈绿、深蓝、淡紫三段，红区换粉色，字深蓝紫
    {0xF8F4FD, 0xF8F4FD, 0xF8F4FD, 0xF8F4FD, 0xDCD6EE, 0,
     0x14C84E, 0x0656F8, 0x7488F0, 0xE2DEEC, 0x8F87AE, 0x3A3456, 0xE2DCF0, 0x4463AC, 0xEC78A8,
     0x7C709D, {0xD6D4EC, 0xF8F4FD, 0x8CC8F0, 0x14BE2E}, 0x1FBE58, 0x463C70, 0x242A5D, 0x8D82A0, 0xE2DCEC, 0x2E2C5E, 0x0A46EE, 0x7C709D,
     0xF4F0FB, 0xDCD6EE, 0x75688F, 0x5ACF6E, 0x5E537F, 169},
};

static int s_pal;
static lv_obj_t *s_root;
static DIAL_BSS ride_state_t s_last;
static lv_obj_t *s_speed, *s_rpm, *s_temp, *s_volt, *s_batt;

// 顶上一行：驾驶平顺度（ride_state 的 smooth_pct、smooth_min，算法见 main/smooth.h）。
// 档位灯「柔和绿灯 · 绿N%」：≥70% 绿，40–69% 黄，<40% 红；没有数据灯是暗灰、字是「--」。
// 黄、红档的字（共用字体里没有「一般」「急躁」的「般急躁」，用字库里有的字）。
enum { SM_NONE, SM_GREEN, SM_YELLOW, SM_RED };
typedef struct {
    uint32_t core, mid, title;       // 灯芯、灯芯外一圈、标题字色
} tier_t;
static const tier_t TIER[2][4] = {
    {{0x4A5866, 0x34424F, 0x8A9AAD}, {C_GREEN, 0x58BFA1, C_GREEN},
     {0xF6CF4A, 0xB59A3E, 0xF6CF4A}, {0xF2557A, 0xA8405C, 0xF2557A}},
    {{0xC4C0D4, 0xE2DEEC, 0x8D82A0}, {0x14BE2E, 0x8CC8F0, 0x1FBE58},
     {0xE6A700, 0x8CC8F0, 0xD39A00}, {0xE5487A, 0x8CC8F0, 0xD93A6E}},
};
static const char *const TIER_TITLE[4] = {"--", "柔和绿灯", "中等黄灯", "激进红灯"};
static const char *const TIER_SHORT[4] = {"", "绿", "黄", "红"};
static lv_obj_t *s_halo_mid, *s_halo_core, *s_sm_title, *s_sm_sub;
static int s_sm_pct, s_sm_min;       // 正在显示的值；-2 = 还没画过（重建后强制刷新）

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *font, uint32_t color,
                         int x, int y, const char *text)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(label, text);
    return label;
}

// 缺对应字号时用等比缩放补字高，只允许 90%–110%（230–282）。
static void scale_text(lv_obj_t *label, int scale)
{
    lv_obj_set_style_transform_pivot_x(label, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(label, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(label, scale, 0);
}

static void dot_at(lv_obj_t *p, int x, int y, int radius, uint32_t color)
{
    uk_dot(p, radius, color, LV_ALIGN_TOP_LEFT, x - radius, y - radius);
}

static void ring_dot(lv_obj_t *p, int radius, int angle, int size, uint32_t color)
{
    float rad = angle * 3.14159265f / 180.0f;
    int x = UK_C + (int)lroundf(radius * cosf(rad));
    int y = UK_C + (int)lroundf(radius * sinf(rad));
    dot_at(p, x, y, size, color);
}

static void track(lv_obj_t *p, int radius, int width, int start, int sweep, uint32_t color)
{
    lv_obj_t *arc = uk_arc(p, radius, width, start, sweep, color, color);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_MAIN);
}

static void build(lv_obj_t *p)
{
    const pal_t *P = &PAL[s_pal];
    s_root = p;
    uk_box(p, UK_W, UK_W, 0, P->bg, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    // 弧内侧一圈深蓝缝，再往里是带浅色边线的盘面。
    uk_box(p, 404, 404, LV_RADIUS_CIRCLE, P->seam, 0, LV_ALIGN_CENTER, 0, 0);
    lv_obj_t *panel = uk_box(p, 388, 388, LV_RADIUS_CIRCLE, P->panel, P->panel_border,
                            LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_border_width(panel, s_pal ? 3 : 4, 0);
    lv_obj_set_style_bg_grad_color(panel, lv_color_hex(P->panel_grad), 0);
    lv_obj_set_style_bg_grad_dir(panel, LV_GRAD_DIR_VER, 0);
    // 中央泛蓝的光晕：五层半透明同心圆叠出来，不用复杂渐变。白底没有。
    for (int i = 0; P->glow && i < 5; i++) {
        lv_obj_t *g = uk_dot(p, 175 - i * 30, P->glow, LV_ALIGN_CENTER, 0, 4);
        lv_obj_set_style_bg_opa(g, 36, 0);
    }

    // 外圈三段首尾相接：两端圆头，接缝处中段平头盖住。
    track(p, RING_R, 13, 168, 70, P->green);
    track(p, RING_R, 13, 320, 52, P->white);
    uk_arc(p, RING_R, 13, 238, 82, P->cyan, P->cyan);
    track(p, 223, 3, 320, 17, P->thin);
    // 盘面内圈每 33° 一根短刻度，最后一根落在红弧里。
    uk_ticks(p, 185, 202, 165, 5, 0, 5, 5, 2, 2, P->tick, P->tick, 5, P->tick_last);
    track(p, 197, 9, 136, 39, P->inner);
    track(p, 226, 6, 23, 18, P->outer);
    if (s_pal == 0) {
        // 白圈绿芯圆点：外面一圈半透明白光晕，再一圈深色细边把白圈和绿弧分开，白圈加大加粗，更显眼。
        float a = P->dot_angle * 3.14159265f / 180.0f;
        int dx = (int)lroundf(208 * cosf(a)), dy = (int)lroundf(208 * sinf(a));
        lv_obj_t *halo = uk_dot(p, 16, C_WHITE, LV_ALIGN_CENTER, dx, dy);
        lv_obj_set_style_bg_opa(halo, 70, 0);
        uk_dot(p, 13, P->bg, LV_ALIGN_CENTER, dx, dy);
        uk_dot(p, 11, C_WHITE, LV_ALIGN_CENTER, dx, dy);
        uk_dot(p, 5, C_GREEN, LV_ALIGN_CENTER, dx, dy);
    } else {
        ring_dot(p, RING_R - 6, P->dot_angle, 8, P->green);
    }

    // 固定红区，常亮，不随转速变化（转速只看数字）。
    track(p, 196, 12, 351, 54, P->red);
    // 红弧下端向内折一小段。
    uk_ticks(p, 188, 45, 0, 1, 0, 16, 16, 4, 4, P->red, P->red, -1, 0);
    // 右侧原有两处看不出含义的「--」（372,145 和 378,325）：用户决定整块删掉，位置留空

    dot_at(p, 170, 97, 21, P->halo[0]);
    dot_at(p, 170, 97, 17, P->halo[1]);
    s_halo_mid = uk_dot(p, 12, P->halo[2], LV_ALIGN_TOP_LEFT, 170 - 12, 97 - 12);
    s_halo_core = uk_dot(p, 8, P->halo[3], LV_ALIGN_TOP_LEFT, 170 - 8, 97 - 8);
    // 标题左边缘固定在 197（原来「柔和绿灯」居中在 245 时的左边缘），换成「--」也贴着灯
    s_sm_title = uk_label(p, &font_cnb_24, P->title, LV_ALIGN_LEFT_MID, 197, 87 - UK_C);
    lv_label_set_text(s_sm_title, TIER_TITLE[SM_NONE]);
    s_sm_sub = text_at(p, &font_cnb_24, P->sub, 260, 112, "--%·--分");
    scale_text(s_sm_sub, 236);
    s_sm_pct = s_sm_min = -2;

    s_speed = text_at(p, &font_mb_120, P->speed, 228, 185, "--");
    lv_obj_t *unit = text_at(p, &font_mb_20, P->unit, 225, 243, "KM/H");
    lv_obj_set_style_text_letter_space(unit, 2, 0);
    scale_text(unit, 238);
    uk_box(p, 218, 3, 1, P->line, 0, LV_ALIGN_TOP_LEFT, 119, 264);

    // 8888 与 188° 之间至少留 6 px，转速与水温按 Montserrat 字宽左右错开。
    s_gear = text_at(p, &font_mb_44, P->value, 104, 304, "--");
    scale_text(s_gear, 269);
    s_rpm = text_at(p, &font_mb_56, P->rpm, 203, 306, "--");
    if (s_pal) scale_text(s_rpm, 231);   // 13 的转速数字比 12 矮约 10%
    s_temp = text_at(p, &font_mb_44, P->value, 333, 304, "--");
    scale_text(s_temp, 269);
    text_at(p, &font_cnb_16, P->caption, 107, 348, "档位");
    scale_text(text_at(p, &font_mb_20, P->caption, 210, 348, "RPM"), 238);
    text_at(p, &font_cnb_16, P->caption, 322, 348, "水温");

    // 电压紧跟电池图标，右侧留空。
    lv_obj_t *pill = uk_box(p, 214, 40, 20, P->pill, P->pill_border,
                           LV_ALIGN_CENTER, -6, 421 - UK_C);
    uk_dot(pill, 5, P->green, LV_ALIGN_LEFT_MID, 13, 2);
    lv_obj_t *live = uk_label(pill, &font_cnb_24, P->live, LV_ALIGN_LEFT_MID, 31, 3);
    lv_label_set_text(live, "实时");
    scale_text(live, 236);
    // 汽车蓄电池（公共画法），电量按电瓶电压，没充满的部分画底色
    s_batt = uk_batt(pill, UK_BATT_LINE | UK_BATT_POSTS, 19, 16, P->green, P->batt_bg);
    lv_obj_align(s_batt, LV_ALIGN_LEFT_MID, 101, 2);
    s_volt = uk_label(pill, &font_cnb_24, P->volt, LV_ALIGN_LEFT_MID, 121, 3);
    lv_label_set_text(s_volt, "--");
    scale_text(s_volt, 236);
}

// 平顺度一行：值变了才改字和颜色
static void smooth_show(const ride_state_t *s)
{
    if (s->smooth_pct == s_sm_pct && s->smooth_min == s_sm_min) return;
    s_sm_pct = s->smooth_pct;
    s_sm_min = s->smooth_min;
    bool ok = s_sm_pct >= 0 && s_sm_min >= 0;
    int t = !ok ? SM_NONE : s_sm_pct >= 70 ? SM_GREEN : s_sm_pct >= 40 ? SM_YELLOW : SM_RED;
    const tier_t *T = &TIER[s_pal][t];
    lv_obj_set_style_bg_color(s_halo_core, lv_color_hex(T->core), 0);
    lv_obj_set_style_bg_color(s_halo_mid, lv_color_hex(T->mid), 0);
    uk_text(s_sm_title, "%s", TIER_TITLE[t]);
    uk_color(s_sm_title, T->title);
    if (ok) uk_text(s_sm_sub, "%s%d%%·%d分", TIER_SHORT[t], s_sm_pct, s_sm_min);
    else uk_text(s_sm_sub, "--%%·--分");
}

static void update(const ride_state_t *s)
{
    smooth_show(s);
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    // OBD 各项按自己的 has_ 标志显示：车不支持的那项「--」
    bool obd = s->obd_connected, has_bv = obd && s->has_batt_v;
    uk_batt_set(s_batt, uk_batt_pct_12v(has_bv, s->batt_v));
    s_last = *s;
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));

    if (obd && s->has_rpm) uk_text(s_rpm, "%d", s->rpm);
    else uk_text(s_rpm, "--");
    if (obd && s->has_coolant) uk_text(s_temp, "%d°", s->coolant_c);
    else uk_text(s_temp, "--");
    if (has_bv) uk_text(s_volt, "%.1fV", s->batt_v);
    else uk_text(s_volt, "--");
}

static void create(lv_obj_t *p)
{
    build(p);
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

const dial_t dial_car_triring = {"triring", create, update, NULL, tap, DIAL_MAIN, &s_pal, 2};
