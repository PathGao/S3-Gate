// 黑盘：静态轨道、转速刻度，外侧细弧显示当前转速。
// 两套配色，点一下屏幕切换：0 = 灰蓝轨道白刻度（02），1 = 棕橙轨道（03，版面略大、读数框更紧凑）。
#include "uk.h"
#include "app.h"
#include "s3ext.h"
#include <math.h>

#define RAD(d) ((d) * 3.14159265f / 180.0f)
#define FACE 0x080D13
#define TRACK 0x384050
#define RED 0xEFA173
#define ZONE 0x990B21
#define WHITE 0xDADDD8
#define PINK 0xE0A4AE   // 红区内的中短刻度
#define GREEN 0x2ED47A
#define WARN_BORDER 0xB5535D

#define RPM_START 137
#define RPM_STEP 33
#define RPM_RED 351
#define RPM_END 400   // 红区止于约 40°

static int s_pal;
static lv_obj_t *s_root;
static DIAL_BSS ride_state_t s_last;
static lv_obj_t *s_rpm_arc, *s_speed, *s_val[3];
static lv_obj_t *s_pill, *s_pill_dot, *s_pill_txt, *s_voltage, *s_batt;
// 油门开度（PID 0x11）：细条的亮段和读数。配色 1 只有条没有读数（s_thr_txt = NULL）
static lv_obj_t *s_thr_fill, *s_thr_txt;
static int s_thr_w, s_thr_h;  // 条的全长、粗细（亮段最短 = 粗细，两头圆）
#define DIM_TAG 0x5C6061   // 日/夜 暗的那一半：白字 40% 叠底色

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
static lv_obj_t *s_src;      // 配色 1 顶行的音源状态，配色 0 没有（NULL）

// 在字形的 A8 位图上右倾约 10°。软件渲染器不支持对象 skew。
static int speed_shift(int height)
{
    return (height - 38) * 45;  // 8 位小数，tan(10°) ≈ 45 / 256
}

static int speed_overhang(const lv_font_glyph_dsc_t *glyph, int *left)
{
    *left = speed_shift(glyph->ofs_y) / 256 - 1;
    int top = speed_shift(glyph->ofs_y + glyph->box_h - 1);
    return top / 256 + 2 - *left;
}

static bool speed_glyph(const lv_font_t *font, lv_font_glyph_dsc_t *glyph,
                        uint32_t letter, uint32_t next)
{
    (void)font;
    if (!lv_font_get_glyph_dsc(&font_rc_107, glyph, letter, next)) return false;
    if (glyph->box_h) {
        int left;
        glyph->box_w += speed_overhang(glyph, &left);
        glyph->ofs_x += left;
    }
    return true;
}

static const void *speed_bitmap(lv_font_glyph_dsc_t *glyph, lv_draw_buf_t *buf)
{
    lv_font_glyph_dsc_t src = *glyph;
    src.resolved_font = &font_rc_107;
    int left;
    src.box_w -= speed_overhang(&src, &left);
    if (!lv_font_get_glyph_bitmap(&src, buf)) return NULL;

    // 原字体按未倾斜的行距写入。倒序搬到加宽的行，避免覆盖后续源数据。
    uint32_t src_stride = lv_draw_buf_width_to_stride(src.box_w, LV_COLOR_FORMAT_A8);
    for (int y = src.box_h - 1; y >= 0; y--) {
        uint8_t *dst = buf->data + y * buf->header.stride;
        int shift = speed_shift(src.ofs_y + src.box_h - 1 - y) - left * 256;
        int whole = shift / 256;
        int fraction = shift % 256;
        lv_memmove(dst + whole, buf->data + y * src_stride, src.box_w);
        uint8_t *row = dst + whole;
        row[src.box_w] = 0;
        for (int x = src.box_w; x > 0; x--)
            row[x] = (row[x] * (256 - fraction) + row[x - 1] * fraction + 128) / 256;
        row[0] = (row[0] * (256 - fraction) + 128) / 256;
        lv_memset(dst, 0, whole);
        lv_memset(row + src.box_w + 1, 0, buf->header.stride - whole - src.box_w - 1);
    }
    lv_draw_buf_flush_cache(buf, NULL);
    return buf;
}

static lv_font_t speed_font;

static lv_obj_t *flat_arc(lv_obj_t *p, int r, int w, int start, int sweep, uint32_t c)
{
    lv_obj_t *a = uk_arc(p, r, w, start, sweep, 0, c);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, false, LV_PART_INDICATOR);
    uk_arc_set(a, 1000);
    return a;
}

static lv_obj_t *label(lv_obj_t *p, const lv_font_t *font, uint32_t color,
                       int x, int y, int scale)
{
    lv_obj_t *l = uk_label(p, font, color, LV_ALIGN_CENTER, x, y);
    if (scale != 256) {
        lv_obj_set_style_transform_scale(l, scale, 0);
        lv_obj_set_style_transform_pivot_x(l, lv_pct(50), 0);
        lv_obj_set_style_transform_pivot_y(l, lv_pct(50), 0);
    }
    return l;
}

// 小标签：11 px 粗体白字，字形边缘一圈黑（黑边盖住下面的刻度轨道）。
// 位图字体没有描边，用上下左右各偏 1 px 的四份黑字垫在下面。
// out 不为空时存下五个标签（前四个黑边、最后一个白字），给会变的标签改字用。
static lv_obj_t *tag(lv_obj_t *p, int x, int y, const char *t, uint32_t c)
{
    lv_obj_t *l = NULL;
    static const int8_t d[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
    for (int i = 0; i <= 4; i++) {
        l = uk_label(p, &font_cnb_11, i < 4 ? 0x000000 : c, LV_ALIGN_CENTER,
                               x + (i < 4 ? d[i][0] : 0), y + (i < 4 ? d[i][1] : 0));
        uk_text(l, "%s", t);
    }
    return l;   // 最上面那份（彩字）
}

static void ticks_draw(lv_event_t *e)
{
    lv_area_t bounds;
    lv_obj_get_coords(lv_event_get_target(e), &bounds);
    float cx = bounds.x1 + UK_C, cy = bounds.y1 + UK_C;
    // 每千转之间保留三根细刻。两端的数据框区域只延续粗轨。
    for (int i = 2; i <= 30; i++) {
        float a = RAD(RPM_START + RPM_STEP * i / 4.0f);
        int len = i % 4 == 0 ? 18 : i % 2 == 0 ? 10 : 5;
        lv_draw_line_dsc_t d;
        lv_draw_line_dsc_init(&d);
        d.p1.x = lroundf(cx + (175 - len) * cosf(a));
        d.p1.y = lroundf(cy + (175 - len) * sinf(a));
        d.p2.x = lroundf(cx + 175 * cosf(a));
        d.p2.y = lroundf(cy + 175 * sinf(a));
        d.width = i % 4 == 0 ? 5 : i % 2 == 0 ? 3 : 2;
        d.color = lv_color_hex(i == 28 ? RED : i > 25 ? PINK : WHITE);
        lv_draw_line(lv_event_get_layer(e), &d);
    }
}

// 配色 1（03）的颜色
#define P1_FACE 0x0A0D10
#define P1_RED 0xB02E34      // 红区
#define P1_TICK 0xE0E0E0
#define P1_SEVEN 0xE06A62    // 「7」和第 7 刻
#define P1_ORANGE 0xE88A62   // 第 8 刻、外侧橙弧
#define P1_AMBER 0xE8A458    // 电压异常的字、圆点
#define P1_RING 0x6A5C58
#define P1_BOX 0x15171C
#define P1_BOX_BORDER 0x505660
#define P1_UNIT 0xE2DAD2     // KM/H：偏暖的浅灰白
#define P1_LABEL 0xEBD9C8    // RPM、水温、油门：米白（不是黄）

// 03 的轨道：左下偏橙、顶部深棕、右上又亮一点，用 16 段平头弧拼出渐变
static uint32_t p1_track(float t)
{
    static const uint32_t c[] = {0x5E3C2A, 0x40261B, 0x40261B, 0x74503C};
    float f = LV_CLAMP(0.0f, t, 0.999f) * 3;
    int i = (int)f;
    int k = (int)((f - i) * 256), r = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        int a = (c[i] >> sh) & 0xFF, b = (c[i + 1] >> sh) & 0xFF;
        r |= (a + (b - a) * k / 256) << sh;
    }
    return r;
}

// 配色 1 的刻度：只有整千转长刻，0–6 白、7 偏红、8 橙
static void p1_ticks_draw(lv_event_t *e)
{
    lv_area_t bounds;
    lv_obj_get_coords(lv_event_get_target(e), &bounds);
    float cx = bounds.x1 + UK_C, cy = bounds.y1 + UK_C;
    for (int i = 0; i <= 8; i++) {
        float a = RAD(RPM_START + RPM_STEP * i);
        lv_draw_line_dsc_t d;
        lv_draw_line_dsc_init(&d);
        d.p1.x = lroundf(cx + 172 * cosf(a));
        d.p1.y = lroundf(cy + 172 * sinf(a));
        d.p2.x = lroundf(cx + 190 * cosf(a));
        d.p2.y = lroundf(cy + 190 * sinf(a));
        d.width = 4;
        d.round_start = d.round_end = 1;
        d.color = lv_color_hex(i == 8 ? P1_ORANGE : i == 7 ? P1_SEVEN : P1_TICK);
        lv_draw_line(lv_event_get_layer(e), &d);
    }
}

static void pill_create(lv_obj_t *p, int w, int h, int x, int y, const lv_font_t *f, int gap);

static void build_pal1(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, P1_FACE, 0, LV_ALIGN_CENTER, 0, 0);
    for (int i = 0; i < 16; i++) {
        int a0 = RPM_START + (RPM_RED - RPM_START) * i / 16, a1 = RPM_START + (RPM_RED - RPM_START) * (i + 1) / 16;
        flat_arc(p, 209, 11, a0, a1 - a0, p1_track((i + 0.5f) / 16));
    }
    flat_arc(p, 210, 18, RPM_RED - 6, RPM_END - RPM_RED + 6, P1_RED);
    // 轨道左下端和红区下端是圆头
    uk_dot(p, 5, p1_track(0), LV_ALIGN_CENTER, lroundf(203.5f * cosf(RAD(RPM_START))), lroundf(203.5f * sinf(RAD(RPM_START))));
    uk_dot(p, 9, P1_RED, LV_ALIGN_CENTER, lroundf(201 * cosf(RAD(RPM_END))), lroundf(201 * sinf(RAD(RPM_END))));
    flat_arc(p, 226, 3, 319, 17, P1_TICK);
    flat_arc(p, 219, 3, 19, 16, P1_ORANGE);
    s_rpm_arc = flat_arc(p, 197, 2, RPM_START, RPM_END - RPM_START, 0x7A5640);
    uk_arc_set(s_rpm_arc, 0);
    // 内圈细圆环（03 里圆心比表盘中心高约 6 px）
    lv_obj_t *ring = uk_box(p, 280, 280, LV_RADIUS_CIRCLE, 0, P1_RING, LV_ALIGN_CENTER, 0, -6);
    lv_obj_set_style_bg_opa(ring, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(ring, 2, 0);

    lv_obj_t *ticks = lv_obj_create(p);
    lv_obj_remove_style_all(ticks);
    lv_obj_remove_flag(ticks, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(ticks, UK_W, UK_W);
    lv_obj_center(ticks);
    lv_obj_add_event_cb(ticks, p1_ticks_draw, LV_EVENT_DRAW_MAIN, NULL);
    // 1.5k 和 7k 处两个白点
    for (int i = 0; i < 2; i++) {
        float a = RAD(i ? 5 : 187.5f);
        uk_dot(p, 4, P1_TICK, LV_ALIGN_CENTER, lroundf(190 * cosf(a)), lroundf(190 * sinf(a)));
    }
    for (int i = 1; i <= 7; i++) {
        float a = RAD(RPM_START + RPM_STEP * i);
        lv_obj_t *l = label(p, &font_mxb_16, i == 7 ? P1_SEVEN : P1_TICK,
                            lroundf(157 * cosf(a)), lroundf(157 * sinf(a)), 256);
        uk_text(l, "%d", i);
    }
    // 顶上一行：橙点 + 音源状态（手机 #Z：有可控的播放器时「音乐 播放中 / 已暂停」，没有「--」）
    uk_dot(p, 4, P1_AMBER, LV_ALIGN_CENTER, -62, -132);
    s_src = label(p, &font_cnb_14, P1_TICK, -40, -132, 256);
    uk_text(s_src, "--");

    s_speed = label(p, &font_mxb_96, P1_TICK, -2, -64, 282);
    lv_obj_t *unit = label(p, &font_cnb_12, P1_UNIT, -2, -8, 256);
    lv_obj_set_style_text_letter_space(unit, 6, 0);
    uk_text(unit, "KM/H");

    lv_obj_t *box = uk_box(p, 230, 64, 10, P1_BOX, P1_BOX_BORDER, LV_ALIGN_CENTER, 1, 42);
    static const int x[] = {-86, -10, 75};
    static const char *const unit1[] = {NULL, "RPM", "水温"};
    for (int i = 0; i < 3; i++) {
        s_val[i] = label(box, &font_mb_33, P1_TICK, x[i], -7, 245);
        if (unit1[i]) uk_text(label(box, &font_cnb_14, P1_LABEL, x[i] + (i == 2 ? 1 : 0), 19, 256), "%s", unit1[i]);
    }
    uk_box(box, 2, 44, 0, 0x3A3E46, 0, LV_ALIGN_CENTER, -55, 0);
    uk_box(box, 2, 44, 0, 0x3A3E46, 0, LV_ALIGN_CENTER, 35, 0);

    // 油门在读数框下面，下面一根细条：底条上从左往右亮一段，没有油门数据只画底条
    uk_text(label(p, &font_cnb_16, P1_LABEL, 0, 88, 256), "油门");
    lv_obj_t *thr = uk_box(p, 89, 4, 2, 0x373B43, 0, LV_ALIGN_CENTER, 1, 101);
    s_thr_fill = uk_box(thr, 4, 4, 2, 0x7C9CC4, 0, LV_ALIGN_LEFT_MID, 0, 0);
    s_thr_w = 89;
    s_thr_h = 4;
    s_thr_txt = NULL;

    pill_create(p, 205, 40, 3, 179, &font_cnb_18, 7);

    // 小标签放最后建，压在轨道、刻度和读数框上面
    daynight_create(tag(p, 151, -101, "日/夜", WHITE), WHITE, DIM_TAG);
}

static uint32_t dim_of(uint32_t c, uint32_t bg)
{
    return lv_color_to_u32(lv_color_mix(lv_color_hex(c), lv_color_hex(bg), LV_OPA_30)) & 0xFFFFFF;
}

static void build(lv_obj_t *p)
{
    s_root = p;
    s_src = NULL;
    s_dn = NULL;
    if (s_pal) {
        build_pal1(p);
        return;
    }
    uk_box(p, UK_W, UK_W, 0, FACE, 0, LV_ALIGN_CENTER, 0, 0);
    flat_arc(p, 195, 15, RPM_START, 211, TRACK);
    flat_arc(p, 197, 15, RPM_RED, RPM_END - RPM_RED, ZONE);   // 和灰轨道同宽，外缘约 r197
    flat_arc(p, 205, 3, 321, 17, WHITE);
    flat_arc(p, 208, 3, 20, 17, RED);
    s_rpm_arc = flat_arc(p, 189, 2, RPM_START, RPM_END - RPM_START, 0x49546A);
    uk_arc_set(s_rpm_arc, 0);

    lv_obj_t *ticks = lv_obj_create(p);
    lv_obj_remove_style_all(ticks);
    lv_obj_remove_flag(ticks, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(ticks, UK_W, UK_W);
    lv_obj_center(ticks);
    lv_obj_add_event_cb(ticks, ticks_draw, LV_EVENT_DRAW_MAIN, NULL);
    for (int i = 1; i <= 7; i++) {
        float a = RAD(RPM_START + RPM_STEP * i);
        lv_obj_t *l = label(p, &font_mb_20, i == 7 ? RED : WHITE,
                            lroundf(140 * cosf(a)), lroundf(140 * sinf(a)), 256);
        uk_text(l, "%d", i);
    }

    // 油门开度（PID 0x11）：底条上从左往右亮一段，右边读数；没有数据只画底条、读数「--%」。
    // 这一行（油门 + 条 + 读数）整体水平居中：墨迹 177–288，左右到 x=233 各 56 px。
    uk_text(label(p, &font_cnb_14, WHITE, -43, -109, 256), "油门");
    lv_obj_t *thr = uk_box(p, 52, 6, 2, 0x203952, 0, LV_ALIGN_CENTER, 4, -109);
    s_thr_fill = uk_box(thr, 6, 6, 2, 0x4F8FD0, 0, LV_ALIGN_LEFT_MID, 0, 0);
    s_thr_w = 52;
    s_thr_h = 6;
    // 读数左边缘固定在「--%」居中于 x=45 时的位置，数字变宽只往右长，不压到条
    s_thr_txt = label(p, &font_cnb_14, WHITE, 45, -108, 256);
    uk_text(s_thr_txt, "--%%");
    lv_point_t dz;
    lv_text_get_size(&dz, "--%", &font_cnb_14, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_obj_align(s_thr_txt, LV_ALIGN_LEFT_MID, UK_C + 45 - dz.x / 2, -108);
    speed_font = font_rc_107;
    speed_font.get_glyph_dsc = speed_glyph;
    speed_font.get_glyph_bitmap = speed_bitmap;
    speed_font.static_bitmap = 0;
    s_speed = label(p, &speed_font, WHITE, 3, -30, 264);
    lv_obj_set_style_pad_hor(s_speed, 10, 0);
    uk_text(label(p, &font_mb_20, WHITE, 4, 22, 231), "km/h");

    lv_obj_t *box = uk_box(p, 280, 83, 16, 0x181B23, 0x363845, LV_ALIGN_CENTER, 3, 89);
    // 44 px 的「8888」宽约 116 px，中栏净宽约 113 px，转速取等比下限 90%。
    // 「188°」宽约 94 px，右栏净宽约 97 px，水温缩到 96% 两侧各留约 3 px。
    static const int x[] = {-107, -16, 90};
    static const int scale[] = {256, 231, 246};
    static const char *const unit[] = {"档位", "RPM", "水温"};
    for (int i = 0; i < 3; i++) {
        s_val[i] = label(box, &font_mb_44, WHITE, x[i], -9, scale[i]);
        uk_text(label(box, i == 1 ? &font_mb_20 : &font_cnb_14, WHITE,
                      x[i] + (i == 1 ? 4 : 0), 25, i == 1 ? 231 : 256), "%s", unit[i]);
    }
    uk_box(box, 2, 59, 0, 0x373945, 0, LV_ALIGN_CENTER, -74, 0);
    uk_box(box, 2, 59, 0, 0x373945, 0, LV_ALIGN_CENTER, 41, 0);

    pill_create(p, 187, 36, 9, 170, &font_cnb_14, 5);

    // 这两个是约 9 px 高的粗体小字，字形边缘一圈黑，盖住下面的轨道和红区：日/夜 在第 6 刻上方，
    // 下面一个在三栏右缘外、红区里侧。最后建，压在读数框边框上面。
    daynight_create(tag(p, 148, -86, "日/夜", WHITE), WHITE, DIM_TAG);
}

static void pill_create(lv_obj_t *p, int w, int h, int x, int y, const lv_font_t *f, int gap)
{
    s_pill = uk_box(p, w, h, h / 2, 0x11101A, GREEN, LV_ALIGN_CENTER, x, y);
    if (s_pal) lv_obj_set_style_border_width(s_pill, 2, 0);
    lv_obj_t *row = lv_obj_create(s_pill);
    lv_obj_remove_style_all(row);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, gap, 0);
    lv_obj_center(row);
    s_pill_dot = uk_dot(row, 3, GREEN, LV_ALIGN_DEFAULT, 0, 0);
    s_pill_txt = uk_label(row, f, GREEN, LV_ALIGN_DEFAULT, 0, 0);
    uk_box(row, 1, 10, 0, 0x52404A, 0, LV_ALIGN_DEFAULT, 0, 0);
    // 电池（公共画法）：线框三格，正极帽在左，电量按电瓶电压从右往左亮格
    s_batt = uk_batt(row, UK_BATT_CELLS3 | UK_BATT_LEFT, s_pal ? 24 : 22, s_pal ? 12 : 11, GREEN, dim_of(GREEN, 0x081712));
    s_voltage = label(row, &font_mb_20, GREEN, 0, 0, s_pal ? 256 : 231);
}

static void create(lv_obj_t *p)
{
    build(p);
}

static void update(const ride_state_t *s)
{
    daynight_set(s);
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_val[0], "%c", s->gear);
    else uk_text(s_val[0], "--");
    s_last = *s;
    // OBD 各项按自己的 has_ 标志显示：车不支持的那项「--」，弧和条不走
    bool obd = s->obd_connected;
    bool has_rpm = obd && s->has_rpm, has_bv = obd && s->has_batt_v;
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
    int rpm = has_rpm ? s->rpm : 0;
    uk_arc_set(s_rpm_arc, rpm >= 7000 ? 1000 : rpm <= 0 ? 0 : rpm * 1000 / 7000);
    uk_arc_color(s_rpm_arc, rpm > 6000 ? 0xB7554B : s_pal ? 0x7A5640 : 0x49546A);
    uk_text(s_val[1], has_rpm ? "%d" : "--", s->rpm);
    uk_text(s_val[2], obd && s->has_coolant ? "%d°" : "--", s->coolant_c);
    bool thr = obd && s->has_throttle;
    int tp = thr ? LV_CLAMP(0, s->throttle_pct, 100) : 0;
    uk_show(s_thr_fill, tp > 0);
    if (tp > 0) lv_obj_set_width(s_thr_fill, LV_MAX(s_thr_h, (s_thr_w * tp + 50) / 100));
    if (s_thr_txt) {
        if (thr) uk_text(s_thr_txt, "%d%%", tp);
        else uk_text(s_thr_txt, "--%%");
    }

    bool bad = has_bv && s->batt_v < 12.0f;
    uint32_t c = bad ? (s_pal ? P1_AMBER : RED) : GREEN;
    uk_bg(s_pill, bad ? 0x11101A : 0x081712);
    lv_obj_set_style_border_color(s_pill, lv_color_hex(bad ? (s_pal ? 0xD05A64 : WARN_BORDER) : 0x246A43), 0);
    uk_bg(s_pill_dot, c);
    uk_color(s_pill_txt, c);
    uk_color(s_voltage, c);
    // 没亮的格子：本色 30% 叠在胶囊底色上
    uk_batt_color(s_batt, c, dim_of(c, bad ? 0x11101A : 0x081712));
    uk_batt_set(s_batt, uk_batt_pct_12v(has_bv, s->batt_v));

    uk_text(s_pill_txt, "%s", obd ? (bad ? "电压异常" : "实时") : "--");
    uk_text(s_voltage, has_bv ? "%.1fV" : "--V", s->batt_v);
    if (s_src) {
        // 「--」照原位置居中在 -40；长文字从橙点右边起排，免得盖住橙点
        const char *t = !s->music_have ? "--" : s->music_playing ? "音乐 播放中" : "音乐 已暂停";
        uk_text(s_src, "%s", t);
        lv_point_t sz;
        lv_text_get_size(&sz, t, &font_cnb_14, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        lv_obj_align(s_src, LV_ALIGN_CENTER, LV_MAX(-40, -52 + sz.x / 2), -132);
    }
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

const dial_t dial_car_black = {"black", create, update, NULL, tap, DIAL_MAIN, &s_pal, 2};
