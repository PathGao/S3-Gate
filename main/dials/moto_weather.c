// 摩托 · 天气（侧页）
// 三页，点一下屏幕轮换（有 #WX 才有后两页）：
//   主页：地名·天气（图片栏 3）、天气图标 + 大字温度、风·湿度（图片栏 4）、逐小时 6 组或按天 4 组（#W）；
//   RAIN / AIR：降雨描述（栏 7）、未来 2 小时雨量柱、空气描述（栏 8）、AQI（#WX）；
//   ALERT：预警标题、正文、建议（栏 9–11）。来了新预警（标题哈希变了）且正停在本页时直接跳到这一页。
// 行为：主表盘右边一页；没有数据或数据超过 15 分钟时发 T,W 请求（停在本页时最多 30 秒一次）；
// 导航中看 15 秒或快到路口自动回主表盘（app.c）。
#include "uk.h"
#include "app.h"
#include "ble.h"
#include <math.h>
#include <string.h>

// 更紧的 5x7 点阵字（fonts/make_pixel5x7n.py）：点距同 font_p5，步进 = 5 点 + 1 px。
// 字等宽，目标步进：大标题 15.9 px、NEXT 2H 行 10.7 px、页脚 5.4 px。
// 页脚 1 px 点只能取 5 或 6：取 5（字间无空隙，照片辉光下也几乎贴字），等比缩 90% 会丢行列、字形破。

#define C_CYAN   0x45FAFE   // 照片标题、AQI、零雨量线实测 #43–4A FA–FC FE
#define C_GREY   0x7B7B7B
#define C_BLUE   0x78AFFF
#define C_ORANGE 0xFF7A1A
#define WX_SUN   0xFFCC00
#define WX_CLOUD 0xEEF9FF
#define WX_DARK  0x8C8C8C
#define WX_RAIN  0x4AA8FF
#define WX_DUST  0xC49640
#define C_BAR    0x48FCFF   // 雨量柱：照片零值线实测 #48FCFF
#define C_DOT    0x3C7BE6   // 分页点：三张照片六处实测均值
#define C_WIND   0xD6FEFE   // 风·湿度行：照片实测 #D6FEFE

// 像素字（font_p5_*，GLCD 5×7 风格）的顶边：按照片墨迹顶边对齐
#define TEMP_X   247
#define TEMP_Y   143
#define HOUR_Y   272
#define HTEMP_Y  333
#define FOOT0_Y  386
#define RTITLE_Y 72
#define RMAX_Y   239
#define AQI_Y    322
#define FOOT1_Y  381
#define ATITLE_Y 80
#define AFOOT1_Y 349
#define AFOOT2_Y 380

#define ASK_EVERY_MS 30000
#define OLD_MS (15 * 60 * 1000)
#define WX_SCALE_MIN 231  // ceil(0.90 * LV_SCALE_NONE)
#define WX_SCALE_MAX 281  // floor(1.10 * LV_SCALE_NONE)

static lv_obj_t *s_p0, *s_p1, *s_p2;
static lv_obj_t *s_none_icon, *s_none_msg, *s_none_title;
typedef struct {
    lv_obj_t *image, *missing;
    int scale;
    int max_width, max_height;
} wx_text_image_t;

static wx_text_image_t s_place, s_wind, s_rain_txt, s_air, s_al[3];
static lv_obj_t *s_icon, *s_temp, *s_deg, *s_foot;
static lv_obj_t *s_col[MN_WX_FC_MAX], *s_col_t[MN_WX_FC_MAX], *s_col_i[MN_WX_FC_MAX], *s_col_v[MN_WX_FC_MAX],
    *s_col_r[MN_WX_FC_MAX];
static lv_obj_t *s_bars, *s_rain_max, *s_aqi;
static lv_obj_t *s_al_title, *s_al_n;
static int s_detail;
static bool s_can_switch, s_tag_ok;
static uint32_t s_tag;
static int64_t s_ask_ms;

// ================= 天气图标=================

typedef struct {
    int id;
    float s;   // 图标半宽
} wxi_t;

static void disc(lv_layer_t *L, float x, float y, float r, uint32_t c)
{
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = (int32_t)lroundf(x);
    d.center.y = (int32_t)lroundf(y);
    d.radius = (uint16_t)lroundf(r);
    d.width = d.radius;
    d.start_angle = 0;
    d.end_angle = 360;
    d.color = lv_color_hex(c);
    lv_draw_arc(L, &d);
}

static void wline(lv_layer_t *L, float x0, float y0, float x1, float y1, float w, uint32_t c)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1.x = x0; d.p1.y = y0; d.p2.x = x1; d.p2.y = y1;
    d.width = (int32_t)lroundf(w);
    d.round_start = d.round_end = 1;
    d.color = lv_color_hex(c);
    lv_draw_line(L, &d);
}

static void wtri(lv_layer_t *L, float x1, float y1, float x2, float y2, float x3, float y3, uint32_t c)
{
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.p[0].x = x1; d.p[0].y = y1; d.p[1].x = x2; d.p[1].y = y2; d.p[2].x = x3; d.p[2].y = y3;
    d.color = lv_color_hex(c);
    lv_draw_triangle(L, &d);
}

static void sun(lv_layer_t *L, float cx, float cy, float r)
{
    for (int k = 0; k < 8; k++) {
        float a = k * 3.14159265f / 4;
        wline(L, cx + cosf(a) * r * 1.35f, cy + sinf(a) * r * 1.35f, cx + cosf(a) * r * 1.75f,
              cy + sinf(a) * r * 1.75f, fmaxf(2, r * 0.18f), WX_SUN);
    }
    disc(L, cx, cy, r, WX_SUN);
}

static void moon(lv_layer_t *L, float cx, float cy, float r)
{
    disc(L, cx, cy, r, WX_SUN);
    disc(L, cx + r * 0.45f, cy - r * 0.3f, r * 0.82f, 0x000000);
}

// 云：三个圆 + 圆角底座
static void cloud(lv_layer_t *L, float cx, float cy, float s, uint32_t c)
{
    disc(L, cx - s * 0.5f, cy + s * 0.08f, s * 0.42f, c);
    disc(L, cx + s * 0.05f, cy - s * 0.2f, s * 0.58f, c);
    disc(L, cx + s * 0.55f, cy + s * 0.12f, s * 0.38f, c);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(c);
    d.radius = (int)(s * 0.25f);
    lv_area_t a = {(int)(cx - s * 0.92f), (int)(cy + s * 0.02f), (int)(cx + s * 0.92f), (int)(cy + s * 0.52f)};
    lv_draw_rect(L, &d, &a);
}

static void wxi_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    wxi_t *w = lv_obj_get_user_data(o);
    lv_layer_t *L = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    float cx = (a.x1 + a.x2 + 1) / 2.0f, cy = (a.y1 + a.y2 + 1) / 2.0f, s = w->s;
    switch (w->id) {
    case 0: sun(L, cx, cy, s * 0.55f); break;
    case 10: moon(L, cx, cy, s * 0.7f); break;
    case 1: case 11:
        if (w->id == 1) sun(L, cx + s * 0.3f, cy - s * 0.3f, s * 0.42f);
        else moon(L, cx + s * 0.3f, cy - s * 0.35f, s * 0.5f);
        cloud(L, cx - s * 0.12f, cy + s * 0.2f, s * 0.78f, WX_CLOUD);
        break;
    case 3: case 4: case 8: {
        int drops = w->id == 4 ? 4 : 3;
        for (int k = 0; k < drops; k++) {
            float x = cx + (k - (drops - 1) / 2.0f) * s * 0.42f;
            if (w->id == 8 && k % 2) disc(L, x - s * 0.08f, cy + s * 0.72f, s * 0.11f, 0xFFFFFF);
            else wline(L, x, cy + s * 0.5f, x - s * 0.16f, cy + s * 0.92f, fmaxf(2, s * 0.1f), WX_RAIN);
        }
        cloud(L, cx, cy - s * 0.2f, s * 0.9f, w->id == 4 ? WX_DARK : WX_CLOUD);
        break;
    }
    case 5: {
        cloud(L, cx, cy - s * 0.25f, s * 0.9f, WX_DARK);
        float x = cx, y = cy + s * 0.2f;   // 闪电
        wtri(L, x + s * 0.12f, y, x - s * 0.22f, y + s * 0.42f, x + s * 0.02f, y + s * 0.42f, WX_SUN);
        wtri(L, x + s * 0.1f, y + s * 0.3f, x - s * 0.12f, y + s * 0.85f, x + s * 0.2f, y + s * 0.3f, WX_SUN);
        break;
    }
    case 6:
        cloud(L, cx, cy - s * 0.2f, s * 0.9f, WX_CLOUD);
        for (int k = 0; k < 3; k++) disc(L, cx + (k - 1) * s * 0.42f, cy + s * 0.68f + (k % 2) * s * 0.18f, s * 0.11f, 0xFFFFFF);
        break;
    case 7: case 9:
        for (int k = 0; k < 4; k++) {
            float y = cy - s * 0.45f + k * s * 0.3f, off = (k % 2) * s * 0.18f;
            wline(L, cx - s * 0.75f + off, y, cx + s * 0.6f + off, y, fmaxf(3, s * 0.16f), w->id == 9 ? WX_DUST : WX_DARK);
        }
        break;
    default: cloud(L, cx, cy, s * 0.95f, WX_CLOUD);
    }
}

static void free_ud(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_free(lv_obj_get_user_data(o));
}

// (cx, cy) 是图标中心，s 半宽
static lv_obj_t *wx_icon(lv_obj_t *p, float s, int cx, int cy)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    int sz = (int)(s * 2.2f);
    lv_obj_set_size(o, sz, sz);
    lv_obj_set_pos(o, cx - sz / 2, cy - sz / 2);
    wxi_t *w = lv_malloc_zeroed(sizeof(wxi_t));
    w->s = s;
    w->id = -1;
    lv_obj_set_user_data(o, w);
    lv_obj_add_event_cb(o, wxi_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(o, free_ud, LV_EVENT_DELETE, NULL);
    return o;
}

static void wx_icon_set(lv_obj_t *o, int id)
{
    wxi_t *w = lv_obj_get_user_data(o);
    if (w->id == id) return;
    w->id = id;
    lv_obj_invalidate(o);
}

// ================= 雨量柱 =================

typedef struct {
    int n, v[MN_RAIN_MAX];
} bars_t;

static void bars_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    bars_t *b = lv_obj_get_user_data(o);
    lv_layer_t *L = lv_event_get_layer(e);
    int peak = 1;
    for (int i = 0; i < b->n; i++) peak = LV_MAX(peak, b->v[i]);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    for (int i = 0; i < b->n; i++) {
        int x1 = 108 + i * 246 / b->n;
        int x2 = 108 + (i + 1) * 246 / b->n - 1;
        int h = LV_MAX(4, b->v[i] * 72 / peak);
        d.bg_color = lv_color_hex(b->v[i] < 0 ? C_GREY : C_BAR);
        lv_area_t a = {x1, 229 - h, x2 - (i + 1 < b->n), 228};
        lv_draw_rect(L, &d, &a);
    }
}

// ================= 页面 =================

static lv_obj_t *page(lv_obj_t *p)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, UK_W, UK_W);
    return o;
}

// 度数小圆圈
static lv_obj_t *deg_ring(lv_obj_t *p, int r, int w, uint32_t c)
{
    lv_obj_t *o = uk_box(p, 2 * r, 2 * r, LV_RADIUS_CIRCLE, 0, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(c), 0);
    lv_obj_set_style_border_width(o, w, 0);
    return o;
}

static lv_obj_t *weather_label(lv_obj_t *p, const lv_font_t *font, uint32_t color,
                               int x, int y, int scale)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_TOP_MID, x, y);
    if (scale != LV_SCALE_NONE) {
        lv_obj_set_style_transform_pivot_x(label, lv_pct(50), 0);
        lv_obj_set_style_transform_pivot_y(label, 0, 0);
        lv_obj_set_style_transform_scale(label, scale, 0);
    }
    return label;
}

// 同一张手机位图右移 1 px 叠绘，加粗笔画。
static void text_image_weight(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    const void *src = lv_image_get_src(o);
    if (!src) return;
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.base.layer = lv_event_get_layer(e);
    lv_obj_init_draw_image_dsc(o, LV_PART_MAIN, &d);
    d.src = src;
    d.scale_x = d.scale_y = lv_image_get_scale_x(o);
    d.antialias = lv_image_get_antialias(o);
    lv_image_get_pivot(o, &d.pivot);
    d.opa = LV_OPA_MIX2(d.opa, LV_OPA_70);
    lv_obj_get_coords(o, &d.image_area);
    lv_area_move(&d.image_area, 1, 0);
    lv_draw_image(d.base.layer, &d, &d.image_area);
}

static void text_image_draw_margin(lv_event_t *e)
{
    int32_t *size = lv_event_get_param(e);
    *size += 1;
}

static wx_text_image_t text_image(lv_obj_t *p, int slot, int y, int tint,
                                  int scale, int max_width, int max_height)
{
    lv_obj_t *image = uk_timg(p, slot, y, tint);
    // 预警正文和建议保留常规字重。
    if (slot <= 9) {
        lv_obj_add_event_cb(image, text_image_weight, LV_EVENT_DRAW_MAIN, NULL);
        lv_obj_add_event_cb(image, text_image_draw_margin, LV_EVENT_REFR_EXT_DRAW_SIZE, NULL);
    }
    lv_obj_t *missing = uk_label(p, &font_p5_16, C_GREY, LV_ALIGN_TOP_MID, 0, y + 5);
    lv_label_set_text(missing, "--");
    return (wx_text_image_t){image, missing, scale, max_width, max_height};
}

static void text_image_update(wx_text_image_t *line, const ride_state_t *s, bool show)
{
    bool have = show && uk_timg_update(line->image, s);
    if (have) {
        const lv_image_dsc_t *src = lv_image_get_src(line->image);
        int width_scale = line->max_width * LV_SCALE_NONE / src->header.w;
        int height_scale = line->max_height * LV_SCALE_NONE / src->header.h;
        int scale = LV_MIN(line->scale, LV_MIN(width_scale, height_scale));
        // 手机发来的是整张位图，超出槽位时无法重新排字。
        have = scale >= WX_SCALE_MIN;
        lv_image_set_scale(line->image, LV_MAX(scale, WX_SCALE_MIN));
    }
    uk_show(line->image, have);
    uk_show(line->missing, show && !have);
}

static int text_width(const lv_obj_t *label, const lv_font_t *font)
{
    const char *text = lv_label_get_text(label);
    lv_point_t size;
    lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return size.x;
}

static int forecast_font(lv_obj_t *label, int max_width)
{
    const lv_font_t *font = &font_p5_16;
    if (text_width(label, font) > max_width) font = &font_p5_8;
    lv_obj_set_style_text_font(label, font, 0);
    return text_width(label, font);
}

static void show_page(void)
{
    uk_show(s_p0, s_detail == 0);
    uk_show(s_p1, s_detail == 1);
    uk_show(s_p2, s_detail == 2);
}

static void create(lv_obj_t *p)
{
    s_detail = 0;
    s_tag_ok = false;
    s_ask_ms = -ASK_EVERY_MS;

    // 主页
    s_p0 = page(p);
    s_none_title = uk_label(s_p0, &font_p5_16, C_GREY, LV_ALIGN_TOP_MID, 0, 70);
    lv_label_set_text(s_none_title, "WEATHER");
    s_none_icon = wx_icon(s_p0, 60, UK_C, 190);
    wx_icon_set(s_none_icon, 1);
    s_none_msg = uk_label(s_p0, &font_p5_24, C_GREY, LV_ALIGN_TOP_MID, 0, 290);
    s_place = text_image(s_p0, 3, 72, 0xFF, WX_SCALE_MIN, 310, 42);
    s_icon = wx_icon(s_p0, 51, 161, 171);
    s_temp = uk_label(s_p0, &font_p5_56, 0xFFFFFF, LV_ALIGN_TOP_LEFT, TEMP_X, TEMP_Y);
    s_deg = deg_ring(s_p0, 12, 5, 0xFFFFFF);
    s_wind = text_image(s_p0, 4, 225, 0xFF, WX_SCALE_MAX, 340, 44);
    lv_obj_set_style_image_recolor(s_wind.image, lv_color_hex(C_WIND), 0);
    for (int i = 0; i < MN_WX_FC_MAX; i++) {
        s_col[i] = page(s_p0);
        s_col_t[i] = weather_label(s_col[i], &font_p5_16, C_BLUE, 0, HOUR_Y, 256);
        s_col_i[i] = wx_icon(s_col[i], 17.5f, UK_C, 311);
        s_col_v[i] = weather_label(s_col[i], &font_p5_16, 0xFFFFFF, 0, HTEMP_Y, 256);
        s_col_r[i] = weather_label(s_col[i], &font_p5_16, WX_RAIN, 0, HTEMP_Y + 20, 256);
    }
    s_foot = weather_label(s_p0, &font_p5n_8, C_BLUE, -3, FOOT0_Y, 256);

    // RAIN / AIR
    s_p1 = page(p);
    lv_label_set_text(weather_label(s_p1, &font_p5n_24, C_CYAN, -3, RTITLE_Y, 256), "RAIN / AIR");
    s_rain_txt = text_image(s_p1, 7, 115, 0xFF, 256, 325, 43);
    s_bars = page(s_p1);
    lv_obj_set_user_data(s_bars, lv_malloc_zeroed(sizeof(bars_t)));
    lv_obj_add_event_cb(s_bars, bars_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(s_bars, free_ud, LV_EVENT_DELETE, NULL);
    s_rain_max = weather_label(s_p1, &font_p5n_16, C_BLUE, -3, RMAX_Y, 256);
    s_air = text_image(s_p1, 8, 276, 0xFF, 256, 335, 43);
    s_aqi = weather_label(s_p1, &font_p5n_24, C_CYAN, -2, AQI_Y, 256);
    lv_label_set_text(weather_label(s_p1, &font_p5n_8, C_BLUE, -2, FOOT1_Y, 256), "QWEATHER - TAP TO SWITCH");

    // ALERT
    s_p2 = page(p);
    s_al_title = weather_label(s_p2, &font_p5n_24, C_CYAN, -1, ATITLE_Y, 256);
    s_al[0] = text_image(s_p2, 9, 130, 0xFF, WX_SCALE_MAX, 320, 60);
    s_al[1] = text_image(s_p2, 10, 200, 0xDC, 256, 340, 63);
    s_al[2] = text_image(s_p2, 11, 270, 0xDC, 256, 330, 49);
    s_al_n = weather_label(s_p2, &font_p5n_8, C_BLUE, -2, 326, 256);
    lv_label_set_text(weather_label(s_p2, &font_p5n_8, C_BLUE, -4, AFOOT1_Y, 256), "MAY BE DELAYED - CHECK OFFICIAL");
    lv_label_set_text(weather_label(s_p2, &font_p5n_8, C_BLUE, -3, AFOOT2_Y, 256), "QWEATHER - TAP TO SWITCH");

    for (int i = 0; i < 3; i++) {
        uk_dot(p, 4, i == 2 ? 0xFFFFFF : C_DOT, LV_ALIGN_TOP_MID, (i - 1) * 18 - 2, 418);
    }
    s_can_switch = false;
    show_page();
}

static const char *const WEEK[] = {"--", "MON", "TUE", "WED", "THU", "FRI", "SAT", "SUN"};

static void main_page(const ride_state_t *s)
{
    const mn_weather_t *w = &s->wx;
    bool have = s->wx_have;
    uk_show(s_none_title, !have);
    uk_show(s_none_icon, !have);
    uk_show(s_none_msg, !have);
    uk_text(s_none_msg, s->phone_connected ? "LOADING..." : "NO PHONE");
    uk_show(s_icon, have);
    uk_show(s_temp, have);
    uk_show(s_deg, have);
    uk_show(s_foot, have);
    text_image_update(&s_place, s, have);
    text_image_update(&s_wind, s, have);
    if (!have) {
        for (int i = 0; i < MN_WX_FC_MAX; i++) uk_show(s_col[i], false);
        return;
    }
    wx_icon_set(s_icon, w->icon);
    uk_text(s_temp, "%d", w->temp);
    const lv_font_t *temp_font = &font_p5_56;
    if (text_width(s_temp, temp_font) > 160) temp_font = &font_p5_40;
    lv_obj_set_style_text_font(s_temp, temp_font, 0);
    // 数字左缘对齐照片 x=247；p5 每字步进 6 点、字宽 5 点，度数圈离墨迹右缘 8 px
    int px = lv_font_get_line_height(temp_font) / 8;
    int ink = text_width(s_temp, temp_font) - px;
    lv_obj_set_pos(s_deg, TEMP_X + ink + 8, 150);

    int max = w->hourly ? MN_WX_FC_MAX : 4;
    int n = LV_MIN(w->n, max);
    int gap = w->hourly ? (n == 6 ? 62 : 68) : 92;
    for (int i = 0; i < MN_WX_FC_MAX; i++) {
        uk_show(s_col[i], i < n);
        if (i >= n) continue;
        lv_obj_set_x(s_col[i], (2 * i - n + 1) * gap / 2 - 2);
        const int16_t *f = w->f[i];
        wx_icon_set(s_col_i[i], f[1]);
        if (w->hourly) {
            if (f[0] >= 0 && f[0] <= 23) uk_text(s_col_t[i], "%02d:00", f[0]);
            else uk_text(s_col_t[i], "--");
            uk_color(s_col_t[i], C_BLUE);
            uk_text(s_col_v[i], "%d\xC2\xB0", f[2]);
            lv_obj_align(s_col_v[i], LV_ALIGN_TOP_MID, 0, HTEMP_Y);
            forecast_font(s_col_v[i], gap - 6);
            uk_show(s_col_r[i], f[3] >= 10);
            uk_text(s_col_r[i], "%d%%", f[3]);
            forecast_font(s_col_r[i], gap - 8);
        } else {
            uk_text(s_col_t[i], "%s", i == 0 ? "TODAY" : WEEK[f[0] >= 1 && f[0] <= 7 ? f[0] : 0]);
            uk_color(s_col_t[i], i == 0 ? C_CYAN : C_BLUE);
            uk_text(s_col_v[i], "%d/%d", f[2], f[3]);
            lv_obj_align(s_col_v[i], LV_ALIGN_TOP_MID, 0, HTEMP_Y + 8);
            if (forecast_font(s_col_v[i], gap - 8) > gap - 8) {
                uk_text(s_col_v[i], "%d/\n%d", f[2], f[3]);
                lv_obj_align(s_col_v[i], LV_ALIGN_TOP_MID, 0, HTEMP_Y);
                forecast_font(s_col_v[i], gap - 8);
            }
            uk_show(s_col_r[i], false);
        }
        forecast_font(s_col_t[i], gap - 8);   // 时刻之间至少留 8 px，6 列时退到 1 倍字
    }
    const char *time = w->time[0] ? w->time : "--";
    const char *hint = s->wx_extra && s->wx2.alerts > 0 ? " ! TAP" : " TAP";
    uk_text(s_foot, "QWEATHER %.*s%s", (int)sizeof w->time, time, hint);
}

static void rain_page(const ride_state_t *s)
{
    text_image_update(&s_rain_txt, s, true);
    const mn_wx_t *x = &s->wx2;
    bars_t *b = lv_obj_get_user_data(s_bars);
    int n = LV_MIN(x->rain_n, MN_RAIN_MAX);
    int peak = -1;
    bool changed = b->n != n;
    b->n = n;
    for (int i = 0; i < n; i++) {
        changed |= b->v[i] != x->rain[i];
        b->v[i] = x->rain[i];
        peak = LV_MAX(peak, b->v[i]);
    }
    if (changed) lv_obj_invalidate(s_bars);
    if (peak >= 0) uk_text(s_rain_max, "NEXT 2H  MAX %d.%02d mm/5m", peak / 100, peak % 100);
    else uk_text(s_rain_max, "NEXT 2H  MAX --");
    text_image_update(&s_air, s, true);
    if (x->aqi < 0) uk_text(s_aqi, "AQI --");
    else uk_text(s_aqi, "AQI %d", x->aqi);
    uk_color(s_aqi, x->aqi < 0 ? C_GREY : C_CYAN);
}

static void alert_page(const ride_state_t *s)
{
    const mn_wx_t *x = &s->wx2;
    bool active = x->alerts > 0;
    uk_text(s_al_title, active ? "WEATHER ALERT" : "ALERT STATUS");
    uk_color(s_al_title, active && x->level >= 3 ? C_ORANGE : C_CYAN);
    text_image_update(&s_al[0], s, true);
    for (int i = 1; i < 3; i++) text_image_update(&s_al[i], s, active);
    uk_show(s_al_n, x->alerts > 1);
    uk_text(s_al_n, "%d ALERTS - DETAILS ON PHONE", x->alerts);
}

static void update(const ride_state_t *s)
{
    // 没数据或旧了：要一次（停在本页最多 30 秒一次）
    if (s->phone_connected && (!s->wx_have || uk_now_ms - s->wx_ms > OLD_MS) && uk_now_ms - s_ask_ms > ASK_EVERY_MS) {
        ble_phone_send("T,W");
        s_ask_ms = uk_now_ms;
    }

    s_can_switch = s->wx_have && s->wx_extra;
    // 预先更新三页，点击时直接切换可见性。
    main_page(s);
    if (!s_can_switch) s_detail = 0;
    if (s->wx_extra) {
        if (s_can_switch && s_tag_ok && s->wx2.alerts > 0 && s->wx2.alert_tag != s_tag) s_detail = 2;
        s_tag = s->wx2.alert_tag;
        s_tag_ok = true;
    }
    if (s_can_switch) {
        rain_page(s);
        alert_page(s);
    }
    show_page();
}

static void tap(int x, int y)
{
    (void)x;
    (void)y;
    if (!s_can_switch) return;
    s_detail = (s_detail + 1) % 3;
    show_page();
}

const dial_t dial_moto_weather = {"weather", create, update, NULL, tap, DIAL_WEATHER};
