// 汽车 · 插画皮肤：整张插画底上叠车速、油门、读数栏（档位 | 转速 | 水温）和底部电压胶囊。
// 三套皮肤，点一下屏幕切换：0 = 霓虹夕阳，1 = 紫色立绘，2 = 像素熊霓虹山。
// 插画需要底图（还没有），这里先用和插画同色调的渐变占位。
#include <math.h>
#include "uk.h"
#include "app.h"
#include "s3ext.h"

#ifndef CAR_SKIN_DEFAULT
#define CAR_SKIN_DEFAULT 0
#endif
#define SKIN_N 3

typedef struct { int y0, y1; uint32_t c0, c1; } band_t;

// 读数栏：外框、档位格、两条竖分隔、转速和水温（数字中心、标签中心）
typedef struct {
    int x, y, w, h, r;
    uint32_t border, fill;
    bool gear_box;               // 档位放在浅色方块里（霓虹夕阳）
    int gx, gy, gw, gh;          // 档位方块
    uint32_t gear_fill, gear_border, gear_text;
    int gear_cx, gear_cy;        // 档位字中心
    int div_x[2], div_y0, div_y1;
    uint32_t div_c;
    int rpm_cx, rpm_cy, temp_cx, temp_cy;
    uint32_t rpm_c, temp_c;
    int rpm_lx, rpm_ly, temp_lx, temp_ly;
    uint32_t label_c;
} info_t;

// 底部电压胶囊
typedef struct {
    int x, y, w, h;
    uint32_t border, fill, text, divider;
    int dot_x, text_x, cy, div_x, bat_x, volt_x;
} pill_t;

static const band_t BG0[] = {
    {0, 60, 0x1E1050, 0x2C1870},
    {60, 100, 0x2C1870, 0xDC46AC},
    {100, 160, 0xDC46AC, 0xE45AA4},
    {160, 205, 0xE45AA4, 0xE09CA8},
    {205, 300, 0xE09EA4, 0xD8A88C},
    {300, 336, 0xC08070, 0x8A4048},
    {336, 380, 0x5A2440, 0x2A1035},
    {380, 466, 0x22092E, 0x0A050E},
};
static const band_t BG1[] = {
    {0, 120, 0x281850, 0x3A1A6A},
    {120, 260, 0x3A1A6A, 0x6A4A90},
    {260, 320, 0x6A4A90, 0x221446},
    {320, 466, 0x221446, 0x100C1C},
};
static const band_t BG2[] = {
    {0, 60, 0x0A101E, 0x1A1C3A},
    {60, 300, 0x1C1E3E, 0x161830},
    {300, 466, 0x141628, 0x0C0E18},
};

static const info_t INFO[SKIN_N] = {
    {93, 292, 288, 76, 16, 0xC0508A, 0x241020,
     true, 98, 297, 64, 66, 0xD6CED4, 0xE3B3D4, 0x7A6A78, 130, 330,
     {167, 276}, 300, 360, 0x3A2A3A,
     221, 318, 325, 315, 0xB0E0DC, 0xDDD0DB,
     221, 355, 326, 353, 0xD5CFD7},
    {98, 320, 266, 72, 14, 0x7E64AC, 0x1C0C4C,
     false, 0, 0, 0, 0, 0, 0, 0xD8D0E1, 132, 353,
     {166, 270}, 330, 382, 0x5A4A80,
     217, 345, 316, 347, 0xD7D2DF, 0xD7D2DF,
     216, 376, 315, 379, 0xD1CEDC},
    {112, 302, 242, 60, 14, 0x2E88B0, 0x132338,
     false, 0, 0, 0, 0, 0, 0, 0xD8DAC4, 142, 333,
     {172, 263}, 310, 354, 0x2A7AA8,
     217, 326, 308, 326, 0xE8ECEC, 0xE8ECEC,
     217, 350, 308, 350, 0xC0C8D4},
};

static const pill_t PILL[SKIN_N] = {
    // 0、1 两套比原量位置上移 6 px（用户 D38：贴圆屏下缘，两侧圆角被切），胶囊里各项中线和胶囊中线对齐
    {129, 403, 211, 42, 0xD06880, 0x221016, 0xEAAA7C, 0x3E3C58, 146, 157, 424, 235, 242, 261},
    {128, 406, 207, 42, 0xBC6C80, 0x240C14, 0xEAAA7C, 0x3E3C58, 143, 154, 427, 232, 238, 259},
    {139, 385, 188, 35, 0xE04050, 0x1C0C18, 0xDE9B68, 0x5A3A50, 155, 164, 402, 240, 245, 264},
};

static int s_skin = CAR_SKIN_DEFAULT;
static lv_obj_t *s_root, *s_speed, *s_gear, *s_rpm, *s_temp, *s_state, *s_volt, *s_thr, *s_batt;
static DIAL_BSS ride_state_t s_last;
static bool s_have_last;

static lv_obj_t *text_c(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, t);
    return l;
}

// 左边贴住 x、竖直居中在 y
static lv_obj_t *text_l(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_LEFT_MID, x, y - UK_C);
    lv_label_set_text(l, t);
    return l;
}

static void bands(lv_obj_t *p, const band_t *b, int n)
{
    for (int i = 0; i < n; i++) {
        lv_obj_t *o = uk_box(p, UK_W, b[i].y1 - b[i].y0, 0, b[i].c0, 0, LV_ALIGN_TOP_LEFT, 0, b[i].y0);
        lv_obj_set_style_bg_grad_color(o, lv_color_hex(b[i].c1), 0);
        lv_obj_set_style_bg_grad_dir(o, LV_GRAD_DIR_VER, 0);
    }
}

static lv_obj_t *rect(lv_obj_t *p, int x, int y, int w, int h, int r, uint32_t fill, uint32_t border, int bw)
{
    lv_obj_t *o = uk_box(p, w, h, r, fill, 0, LV_ALIGN_TOP_LEFT, x, y);
    if (bw) {
        lv_obj_set_style_border_color(o, lv_color_hex(border), 0);
        lv_obj_set_style_border_width(o, bw, 0);
    }
    return o;
}

static void seg(lv_obj_t *p, lv_point_precise_t *pt, int n, int w, uint32_t c)
{
    lv_obj_t *l = lv_line_create(p);
    lv_line_set_points(l, pt, n);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(c), 0);
    lv_obj_set_style_line_rounded(l, true, 0);
}

static void edge_arc(lv_obj_t *p, int r, int w, int a0, int a1, uint32_t c)
{
    lv_obj_t *a = uk_arc(p, r, w, a0, a1 - a0, c, c);
    lv_obj_set_style_arc_rounded(a, true, LV_PART_MAIN);
}

static void info_box(lv_obj_t *p, const info_t *I)
{
    rect(p, I->x, I->y, I->w, I->h, I->r, I->fill, I->border, 2);
    if (I->gear_box) rect(p, I->gx, I->gy, I->gw, I->gh, 10, I->gear_fill, I->gear_border, 2);
    s_gear = text_c(p, &font_mb_33, I->gear_text, I->gear_cx, I->gear_cy, "--");
    for (int i = 0; i < 2; i++)
        uk_box(p, 2, I->div_y1 - I->div_y0, 0, I->div_c, 0, LV_ALIGN_TOP_LEFT, I->div_x[i] - 1, I->div_y0);
    s_rpm = text_c(p, &font_mb_33, I->rpm_c, I->rpm_cx, I->rpm_cy, "--");
    s_temp = text_c(p, &font_mb_33, I->temp_c, I->temp_cx, I->temp_cy, "--");
    text_c(p, &font_cnb_16, I->label_c, I->rpm_lx, I->rpm_ly, "RPM");
    text_c(p, &font_cnb_16, I->label_c, I->temp_lx, I->temp_ly, "水温");
}

static void volt_pill(lv_obj_t *p, const pill_t *P)
{
    rect(p, P->x, P->y, P->w, P->h, P->h / 2, P->fill, P->border, 2);
    uk_dot(p, 3, P->text, LV_ALIGN_CENTER, P->dot_x - UK_C, P->cy - UK_C);
    s_state = text_l(p, &font_cnb_18, P->text, P->text_x, P->cy, "--");
    uk_box(p, 2, 12, 0, P->divider, 0, LV_ALIGN_TOP_LEFT, P->div_x - 1, P->cy - 6);
    // 电池（公共画法）：线框，正极帽在左，电量按电瓶电压从右往左长
    s_batt = uk_batt(p, UK_BATT_LINE | UK_BATT_LEFT, 16, 10, P->text, UK_BATT_NO_DIM);
    lv_obj_align(s_batt, LV_ALIGN_TOP_LEFT, P->bat_x, P->cy - 5);
    s_volt = text_l(p, &font_mxb_20, P->text, P->volt_x, P->cy, "--");
}

// 日/夜：当前那一半亮，另一半暗显（字色 40% 叠底色）；不知道日夜时两半都暗。
// 日夜由设置键 nig 和手机 #n 合成（s3ext_night，和框架切日夜皮肤同一个来源）。只是显示，不是按钮
static lv_obj_t *s_dn;
static uint32_t s_dn_on, s_dn_off;

static void daynight_create(lv_obj_t *l, uint32_t on, uint32_t off)
{
    s_dn = l;
    s_dn_on = on;
    s_dn_off = off;
    lv_label_set_recolor(l, true);
    uk_color(l, off);   // 「/」和不亮的那一半用底色
}

static void daynight_set(const ride_state_t *s)
{
    if (!s_dn) return;
    int n = s3ext_night(s->night_cfg, s->night_known, s->night_phone);
    uk_text(s_dn, "#%06X 日#/#%06X 夜#", (unsigned)(n == 0 ? s_dn_on : s_dn_off), (unsigned)(n == 1 ? s_dn_on : s_dn_off));
}

static void side_labels(lv_obj_t *p, const lv_font_t *f1, int x1, int y1, uint32_t c, uint32_t dn_dim)
{
    daynight_create(text_c(p, f1, c, x1, y1, "日/夜"), c, dn_dim);
    // 右下不画「表/设」切换格（没有这个功能）
}

static lv_obj_t *speed_label(lv_obj_t *p, const lv_font_t *f, int x, int y, uint32_t c)
{
    lv_obj_t *l = text_c(p, f, c, x, y, "--");
    lv_obj_set_style_pad_hor(l, 12, 0);   // 斜体字形会伸出字框
    return l;
}

// ---- 0 霓虹夕阳 ----
#define THR_CX 233
#define THR_G1 7
#define THR_G2 7
#define THR_BAR_W 87
static int s_thr_x;
static lv_obj_t *s_bar;   // 油门进度：霓虹是槽里的填充，像素熊是青色胶囊里的进度
static DIAL_BSS lv_point_precise_t s_pts[4][3];

static void build_sunset(lv_obj_t *p)
{
    bands(p, BG0, sizeof BG0 / sizeof BG0[0]);
    // 顶部不画胶囊，空着（用户 C71：不显示城市名）
    // 油门一行：标签、槽、百分数三样作为一组水平居中到 x=233（用户 C71 圈注）。数值框固定按最宽的
    // 「100%」留宽、字靠左，数值从「--%」变到「3%」「100%」整组不左右跳。间距照原量：标签到槽 THR_G1，槽到数值 7
    lv_point_t wl, wv;
    lv_text_get_size(&wl, "油门", &font_cnb_14, 3, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_text_get_size(&wv, "100%", &font_cnb_14, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int x0 = THR_CX - (wl.x + THR_G1 + THR_BAR_W + THR_G2 + wv.x) / 2;
    lv_obj_t *thr = text_l(p, &font_cnb_14, 0xDACEDA, x0, 119, "油门");
    lv_obj_set_style_text_letter_space(thr, 3, 0);
    s_thr_x = x0 + wl.x + THR_G1;
    uk_box(p, THR_BAR_W, 6, 3, 0x511262, 0, LV_ALIGN_TOP_LEFT, s_thr_x, 114);
    s_bar = uk_box(p, 6, 6, 3, 0xF0D6EE, 0, LV_ALIGN_TOP_LEFT, s_thr_x, 114);
    s_thr = text_l(p, &font_cnb_14, 0xD6D3CE, s_thr_x + THR_BAR_W + THR_G2, 119, "--%");
    lv_obj_set_width(s_thr, wv.x);
    lv_obj_set_style_text_align(s_thr, LV_TEXT_ALIGN_LEFT, 0);
    lv_label_set_long_mode(s_thr, LV_LABEL_LONG_CLIP);
    // 右缘两段细弧
    edge_arc(p, 228, 3, 322, 339, 0xE8E2F0);
    edge_arc(p, 229, 4, 23, 38, 0xE870B0);
    // 左右翻页箭头和短横
    static const float pts[4][3][2] = {
        {{92.5f, 141}, {52.5f, 159}, {59, 162.5f}},
        {{60, 190}, {97.5f, 180.5f}, {97.5f, 180.5f}},
        {{375, 137.5f}, {411, 155}, {406, 159}},
        {{368.5f, 178}, {406, 187}, {406, 187}},
    };
    for (int i = 0; i < 4; i++) {
        for (int k = 0; k < 3; k++) s_pts[i][k] = (lv_point_precise_t){pts[i][k][0], pts[i][k][1]};
        seg(p, s_pts[i], (i & 1) ? 2 : 3, 3, 0xF0D6EE);
    }
    side_labels(p, &font_cnb_12, 398, 141, 0xECE4EC, 0xE98CC1);
    s_speed = speed_label(p, &font_rcbk_s86, 231, 200, 0xD5D4D4);
    lv_obj_t *u = text_c(p, &font_cnb_11, 0xDACFB6, 232, 263, "KM/H");
    lv_obj_set_style_text_letter_space(u, 8, 0);
}

// ---- 1 紫色立绘 ----
static void build_violet(lv_obj_t *p)
{
    bands(p, BG1, sizeof BG1 / sizeof BG1[0]);
    uk_arc(p, 229, 2, 0, 360, 0x8C76B8, 0x8C76B8);
    edge_arc(p, 214, 10, 145, 215, 0x6A2898);
    edge_arc(p, 214, 10, 325, 395, 0x6A2898);
    // 弧外侧的暗色小菱形刻点
    for (int a = 150; a <= 210; a += 12) {
        for (int side = 0; side < 2; side++) {
            float r = (a + side * 180) * 3.14159265f / 180.0f;
            uk_dot(p, 3, 0x40366A, LV_ALIGN_CENTER, (int)lroundf(220 * cosf(r)), (int)lroundf(220 * sinf(r)));
        }
    }
    uk_dot(p, 2, 0xE8E0F0, LV_ALIGN_CENTER, 378 - UK_C, 148 - UK_C);
    side_labels(p, &font_cnb_12, 399, 148, 0xDACFE0, 0x7F689F);
    rect(p, 129, 200, 208, 30, 15, 0x552E8E, 0xC29BD8, 2);
    s_thr = text_c(p, &font_cnb_16, 0xD4D3DA, 234, 216, "--");
    s_speed = speed_label(p, &font_rcbk_s79, 232, 277, 0xD6D4D7);
}

// ---- 2 像素熊霓虹山 ----
enum { BEAR_TICKS = 18, BEAR_A0 = 168, BEAR_STEP = 12 };
static lv_obj_t *s_tick[BEAR_TICKS];
static lv_point_precise_t s_tick_pts[BEAR_TICKS][2];

static void radial(lv_obj_t *p, lv_point_precise_t *pt, float deg, float r0, float r1, int w, uint32_t c, lv_obj_t **out)
{
    float a = deg * 3.14159265f / 180.0f;
    pt[0] = (lv_point_precise_t){UK_C + r0 * cosf(a), UK_C + r0 * sinf(a)};
    pt[1] = (lv_point_precise_t){UK_C + r1 * cosf(a), UK_C + r1 * sinf(a)};
    lv_obj_t *l = lv_line_create(p);
    lv_line_set_points(l, pt, 2);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(c), 0);
    if (out) *out = l;
}

static void build_bear(lv_obj_t *p)
{
    bands(p, BG2, sizeof BG2 / sizeof BG2[0]);
    // 一圈 18 格方块刻度（转速），亮格青色
    for (int i = 0; i < BEAR_TICKS; i++)
        radial(p, s_tick_pts[i], BEAR_A0 + BEAR_STEP * i, 181, 201, 12, 0x544C86, &s_tick[i]);
    edge_arc(p, 206, 3, 21, 29, 0xE04A78);
    edge_arc(p, 209, 3, 320, 337, 0xDCDCE6);
    daynight_create(text_c(p, &font_cnb_11, 0xCFD2D7, 377, 146, "日/夜"), 0xCFD2D7, 0x616278);
    // 青色胶囊：底槽、进度、文字
    rect(p, 135, 196, 193, 25, 12, 0x1E4A5E, 0x80C4DC, 2);
    s_bar = uk_box(p, 30, 21, 10, 0x23D0D9, 0, LV_ALIGN_TOP_LEFT, 137, 198);
    s_thr = text_c(p, &font_cnb_14, 0xB4CCD2, 233, 208, "--");
    s_speed = text_c(p, &font_mb_82, 0xF0F0F0, 233, 261, "--");
}

static void bear_update(const ride_state_t *s)
{
    // 亮格数：有转速就至少亮 2 格，满 8000 转亮满
    int lit = 0;
    if (s->obd_connected && s->has_rpm && s->rpm > 0) lit = LV_MIN(BEAR_TICKS, 2 + (s->rpm - 1) * 16 / 8000);
    for (int i = 0; i < BEAR_TICKS; i++)
        lv_obj_set_style_line_color(s_tick[i], lv_color_hex(i < lit ? 0x90DCD8 : 0x544C86), 0);
}

static void build(lv_obj_t *p)
{
    s_root = p;
    s_thr = NULL;
    s_bar = NULL;
    s_dn = NULL;
    if (s_skin == 0) build_sunset(p);
    else if (s_skin == 1) build_violet(p);
    else build_bear(p);
    info_box(p, &INFO[s_skin]);
    volt_pill(p, &PILL[s_skin]);
}

static void update(const ride_state_t *s)
{
    daynight_set(s);
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    // OBD 各项按自己的 has_ 标志显示：车不支持的那项「--」
    bool obd = s->obd_connected;
    bool has_rpm = obd && s->has_rpm, has_bv = obd && s->has_batt_v;
    uk_batt_set(s_batt, uk_batt_pct_12v(has_bv, s->batt_v));
    s_last = *s;
    s_have_last = true;
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
    // 没有油门数据
    // 油门：读 ride_state.has_throttle / throttle_pct（PID 0x11），没有就「--」，进度条不画
    bool thr_ok = s->obd_connected && s->has_throttle;
    int pct = thr_ok ? LV_CLAMP(0, s->throttle_pct, 100) : 0;
    char tp[8];
    if (thr_ok) lv_snprintf(tp, sizeof tp, "%d%%", pct); else lv_snprintf(tp, sizeof tp, "--%%");
    if (s_thr) {
        if (s_skin == 0) uk_text(s_thr, "%s", tp);
        else if (s_skin == 1) uk_text(s_thr, "暗影充能 · %s", tp);
        else if (has_rpm) uk_text(s_thr, "RPM %d · 油门 %s", s->rpm, tp);
        else uk_text(s_thr, "RPM -- · 油门 %s", tp);
    }
    if (s_bar) {
        int full = s_skin == 0 ? THR_BAR_W : 189;
        int w = full * pct / 100;
        uk_show(s_bar, thr_ok && w >= 6);
        if (w >= 6) lv_obj_set_width(s_bar, w);
    }
    if (s_skin == 2) bear_update(s);
    if (has_rpm) uk_text(s_rpm, "%d", s->rpm);
    else uk_text(s_rpm, "--");
    if (obd && s->has_coolant) uk_text(s_temp, "%d°", s->coolant_c);
    else uk_text(s_temp, "--");
    if (has_bv) {
        bool bad = s->batt_v < 12.0f || s->batt_v > 15.0f;
        uk_text(s_state, bad ? "电压异常" : "电压正常");
        uk_text(s_volt, "%.1fV", s->batt_v);
    } else {
        uk_text(s_state, "--");
        uk_text(s_volt, "--");
    }
}

static void create(lv_obj_t *p)
{
    build(p);
}

static void tap(int x, int y)
{
    (void)x;
    (void)y;
    s_skin = (s_skin + 1) % SKIN_N;
    lv_obj_t *p = s_root;
    lv_obj_clean(p);
    build(p);
    if (s_have_last) update(&s_last);
}

const dial_t dial_car_skin = {"skin", create, update, NULL, tap, DIAL_MAIN, &s_skin, SKIN_N};
