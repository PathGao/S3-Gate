// 汽车 · 深蓝渐变转速盘：深蓝渐变底，外圈白色粗弧随转速（0–8 千转），6.5 以上红区，
// 上排油门条（没有数据，显示 --%），中间大字车速，下面档位/转速/水温框，底部实时/电压胶囊。
// 底部胶囊写「实时」。
#include <math.h>
#include "uk.h"
#include "app.h"
#include "s3ext.h"
static lv_obj_t *s_gear;

#define BG_EDGE   0x08101C
#define WHITE     0xD4D7D8
#define TEXT      0xDCE2EA
#define UNIT      0xC8DDFB
#define TRACK     0x1F3556
#define RED       0x84153B
#define RED_TICK  0x8A7C8A
#define TICK      0xA8AFB5
#define TICK_MAJ  0xD8E0E6
#define SEVEN     0xDBB9C3
#define THIN_W    0xC0C8CC
#define THIN_Y    0xC0B68E
#define BAR       0x3F4C62
#define BAR_ON    0xD9C060   // 油门条亮段：黄块
static lv_obj_t *s_thr_fill, *s_thr;   // 油门条亮段、读数
#define BOX_BG    0x0E161E
#define BOX_LINE  0x2A3848
#define SEP2      0x50606A
#define SLASH     0x7A6550
#define GEAR_BG   0x42332A
#define TEAL      0xC4E6E9
#define BATT      0xACE4DA
#define DIM_DN    0x5D6471   // 日/夜 暗的那一半：TEXT 40% 叠这里的底色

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

enum {
    SCALE0 = 138, DEG_PER_K = 33,           // 0 千转在 138°，4 千转正顶上，每千转 33°
    ARC_R = 225, ARC_W = 20, TRACK_R = 224, TRACK_W = 17,   // 白弧比底槽宽 3 px
    RED_START = 353, RED_END = 402,        // 6.5–8 千转红区
    MAX_RPM = 8000,
};

static lv_obj_t *s_fill, *s_speed, *s_rpm, *s_temp, *s_volt, *s_batt;

static lv_obj_t *label_at(lv_obj_t *p, const lv_font_t *font, uint32_t color,
                          int x, int y, const char *text)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(label, text);
    return label;
}

// 字不许非等比压窄或拉宽，等比也只许 90%–110%。
static void scale_label(lv_obj_t *label, int scale)
{
    lv_obj_set_style_transform_pivot_x(label, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(label, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(label, LV_CLAMP(231, scale, 281), 0);
}

static lv_obj_t *flat_arc(lv_obj_t *p, int r, int w, int start, int sweep, uint32_t c)
{
    lv_obj_t *a = uk_arc(p, r, w, start, sweep, c, c);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_INDICATOR);
    return a;
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, BG_EDGE, 0, LV_ALIGN_CENTER, 0, 0);
    // 径向渐变：从外到内一圈圈实心圆，颜色按半径插值（屏内中心偏上最亮）。
    static const struct { int r; uint32_t c; } stops[] = {
        {215, 0x08101C}, {175, 0x0B1629}, {140, 0x0E1C36}, {100, 0x10223F}, {55, 0x13284C},
    };
    for (int r = 215; r >= 55; r -= 8) {
        int k = 0;
        while (k < 3 && r < stops[k + 1].r) k++;
        int r0 = stops[k].r, r1 = stops[k + 1].r;
        lv_color_t c = lv_color_mix(lv_color_hex(stops[k + 1].c), lv_color_hex(stops[k].c),
                                    (uint8_t)((r0 - r) * 255 / (r0 - r1)));
        lv_obj_t *g = uk_dot(p, r, 0, LV_ALIGN_CENTER, 0, -10);
        lv_obj_set_style_bg_color(g, c, 0);
    }

    // 外圈：深蓝底槽到 6.5 千转，之后红区；白色转速弧盖在上面。
    flat_arc(p, TRACK_R, TRACK_W, SCALE0, RED_START - SCALE0, TRACK);
    flat_arc(p, TRACK_R, TRACK_W, RED_START, RED_END - RED_START, RED);
    s_fill = uk_arc(p, ARC_R, ARC_W, SCALE0, RED_END - SCALE0, 0, WHITE);
    lv_obj_set_style_arc_rounded(s_fill, false, LV_PART_INDICATOR);
    // 屏幕最外沿两段细弧（封面高清图里能看清是表盘的一部分）：白 5.5–6 千转、黄 7.4–7.9 千转
    flat_arc(p, 234, 4, 321, 16, THIN_W);
    flat_arc(p, 234, 4, 22, 16, THIN_Y);

    // 刻度 0–8 千转，每 0.2 千转一根，整千转长刻度，6.6 起红色
    uk_ticks(p, 199, SCALE0, DEG_PER_K * 8, 40, 5, 13, 20, 3, 3, TICK, TICK_MAJ, 33, RED_TICK);
    static const char *const n[] = {"1", "2", "3", "4", "5", "6", "7"};
    for (int i = 0; i < 7; i++) {
        float a = (SCALE0 + DEG_PER_K * (i + 1)) * 3.14159265f / 180.0f;
        // 字形在行框里偏下 1 px，整圈上移 1 px 才和刻度对正
        scale_label(label_at(p, &font_mxb_16, i == 6 ? SEVEN : TEXT, UK_C + (int)lroundf(164 * cosf(a)),
                             UK_C - 1 + (int)lroundf(164 * sinf(a)), n[i]), 281);
    }
    daynight_create(label_at(p, &font_cnb_12, TEXT, 390, 139, "日/夜"), TEXT, DIM_DN);

    // 上排油门开度（PID 0x11，D25）：黄块从条子左端往右按开度长，读数 N%；没有数据条子空着、读数 --%
    // 油门、条子、读数三项墨迹中线都在 y≈94（和两侧刻度数字 3、5 同一行），
    // 字和条子、条子和读数各隔 8 px，整行墨迹 168–297 水平居中（左右到 x=233 各 65 px）
    label_at(p, &font_cnb_16, TEXT, 183, 95, "油门");
    lv_obj_t *bar = uk_box(p, 57, 4, 2, BAR, 0, LV_ALIGN_TOP_LEFT, 206, 92);
    s_thr_fill = uk_box(bar, 4, 4, 2, BAR_ON, 0, LV_ALIGN_LEFT_MID, 0, 0);
    // 读数左边缘固定在「--%」居中于 x=284 时的位置，数字变宽只往右长，不压到条子
    s_thr = label_at(p, &font_cnb_16, TEXT, 284, 94, "--%");
    lv_point_t dz;
    lv_text_get_size(&dz, "--%", &font_cnb_16, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_obj_align(s_thr, LV_ALIGN_LEFT_MID, 284 - dz.x / 2, 94 - UK_C);

    s_speed = label_at(p, &font_mb_128, TEXT, 234, 175, "--");
    lv_obj_t *unit = label_at(p, &font_cnb_12, UNIT, 231, 250, "KM/H");
    lv_obj_set_style_text_letter_space(unit, 6, 0);

    // 下方数据框：左格棕底放档位。三格之间不画分隔线（四位转速会碰到）
    lv_obj_t *box = uk_box(p, 315, 90, 10, BOX_BG, BOX_LINE, LV_ALIGN_TOP_LEFT, 76, 293);
    lv_obj_set_style_border_width(box, 2, 0);
    uk_box(p, 82, 78, 4, GEAR_BG, 0, LV_ALIGN_TOP_LEFT, 85, 301);
    // 档位格左下角一道浅棕斜线（装饰）
    static lv_point_precise_t slash[] = {{88, 370}, {104, 353}};
    lv_obj_t *sl = lv_line_create(p);
    lv_line_set_points(sl, slash, 2);
    lv_obj_set_style_line_width(sl, 2, 0);
    lv_obj_set_style_line_color(sl, lv_color_hex(SLASH), 0);
    s_gear = label_at(p, &font_mb_44, TEXT, 122, 327, "--");
    scale_label(s_gear, 271);
    label_at(p, &font_cnb_14, TEXT, 123, 374, "档位");

    s_rpm = label_at(p, &font_mb_44, TEXT, 230, 324, "--");
    scale_label(s_rpm, 271);
    lv_obj_t *rpm_l = label_at(p, &font_cnb_14, TEXT, 231, 372, "RPM");
    lv_obj_set_style_text_letter_space(rpm_l, 2, 0);

    // 水温数字和度号同一个字体（Montserrat Bold 自带 °），整体比转速小一号
    s_temp = label_at(p, &font_mb_44, TEXT, 339, 326, "--");
    scale_label(s_temp, 236);
    label_at(p, &font_cnb_14, TEXT, 337, 373, "水温");

    // 底部胶囊：实时 | 电池 电压。各项墨迹中心都在胶囊中线 y≈420，整组左右居中
    lv_obj_t *cap = uk_box(p, 225, 40, 20, BOX_BG, BOX_LINE, LV_ALIGN_TOP_LEFT, 122, 400);
    lv_obj_set_style_border_width(cap, 2, 0);
    uk_dot(p, 3, TEAL, LV_ALIGN_TOP_LEFT, 150, 417);
    label_at(p, &font_cnb_16, TEAL, 197, 420, "实时");
    uk_box(p, 1, 14, 0, SEP2, 0, LV_ALIGN_TOP_LEFT, 239, 413);
    // 汽车蓄电池（公共画法）：顶上两根极柱，电量按电瓶电压
    s_batt = uk_batt(p, UK_BATT_LINE | UK_BATT_POSTS, 16, 13, BATT, UK_BATT_NO_DIM);
    lv_obj_align(s_batt, LV_ALIGN_TOP_LEFT, 247, 414);
    s_volt = uk_label(p, &font_mxb_20, TEXT, LV_ALIGN_LEFT_MID, 266, 420 - UK_C);
    lv_label_set_text(s_volt, "--");
}

static void update(const ride_state_t *s)
{
    daynight_set(s);
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    // OBD 各项按自己的 has_ 标志显示：车不支持的那项「--」，弧和条子不走
    bool obd = s->obd_connected;
    bool has_rpm = obd && s->has_rpm, has_bv = obd && s->has_batt_v;
    uk_batt_set(s_batt, uk_batt_pct_12v(has_bv, s->batt_v));
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
    int rpm = has_rpm ? LV_CLAMP(0, s->rpm, MAX_RPM) : 0;
    uk_arc_set(s_fill, rpm * 1000 / MAX_RPM * DEG_PER_K * 8 / (RED_END - SCALE0));
    if (has_rpm) uk_text(s_rpm, "%d", s->rpm);
    else uk_text(s_rpm, "--");
    if (obd && s->has_coolant) uk_text(s_temp, "%d°", s->coolant_c);
    else uk_text(s_temp, "--");
    if (has_bv) uk_text(s_volt, "%.1fV", s->batt_v);
    else uk_text(s_volt, "--");
    bool thr = obd && s->has_throttle;
    int tp = thr ? LV_CLAMP(0, s->throttle_pct, 100) : 0;
    uk_show(s_thr_fill, tp > 0);
    if (tp > 0) lv_obj_set_width(s_thr_fill, LV_MAX(4, (57 * tp + 50) / 100));
    if (thr) uk_text(s_thr, "%d%%", tp);
    else uk_text(s_thr, "--%%");
}

const dial_t dial_car_bluerpm = {"bluerpm", create, update, NULL, NULL, DIAL_MAIN};
