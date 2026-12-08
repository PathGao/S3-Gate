// 摩托 · 音乐（侧页）
// 「MUSIC」、歌名（图片栏 5）、歌手（栏 6）、状态行、三个圆按钮（上一首 / 播放暂停 / 下一首）、
// 「SWIPE LEFT TO RETURN」、分页点。按钮用蓝色。
// 行为：主表盘左边一页；进来时发 T,M,Q 要状态；点按钮发 T,M,P/T/N,x,y,按钮，没命中或没播放器发
// T,M,H,x,y,按钮。点了先显示 SENT，手机回 #ZACK 换成对应提示，各显示 2.5 秒，2.5 秒没回音显示 NO RESPONSE。
// 平时停在本页方便连续切歌，导航中快到路口才自动回主表盘（app.c）。
#include "uk.h"
#include "app.h"
#include "ble.h"
#include <stdio.h>

#define C_CYAN   0x48FCFF
#define C_GREY   0x7B7B7B
#define C_TEXT   0xA4D7FF
#define C_ORANGE 0xFF7A1A
#define C_BTN    0x0F6AE4
#define C_BTN_OFF 0x101010
#define BTN_X 230
#define BTN_Y 323
#define BTN_STEP 89
#define BTN_R 39
#define BTN_TOUCH_R 44
#define TRACK_MAX_W 370
#define TITLE_SCALE 231    // 90%，等比：(28 + 加粗 2) × 0.9 = 27 px 字高
#define SMALL_SCALE 239    // 93%，等比：(14 + 加粗 1) × 0.93 = 14 px 字高
#define ACK_MS 2500

static lv_obj_t *s_offline, *s_state, *s_btns;
static bool s_linked, s_have, s_playing;
static uint8_t s_actions;   // 现在能按的按钮掩码（#Z 第三项），tap 据此判断

typedef struct {
    int slot, y, height;
    bool heavy;
    lv_obj_t *image, *placeholder;
    int seq;
    bool has_ink;
} track_line_t;

static track_line_t s_song = {.slot = 5, .y = 170, .height = 24, .heavy = true};
static track_line_t s_artist = {.slot = 6, .y = 215, .height = 17, .heavy = false};

typedef struct {
    uint8_t on;      // 能按的按钮：#Z 的掩码 1 上一首 2 播放暂停 4 下一首（下标 i 对应 1 << i），没会话为 0
    bool playing;
} btns_t;

static void btns_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    btns_t *b = lv_obj_get_user_data(o);
    lv_layer_t *L = lv_event_get_layer(e);
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.radius = BTN_R;
    d.width = BTN_R;
    d.start_angle = 0;
    d.end_angle = 360;
    lv_draw_triangle_dsc_t t;
    lv_draw_triangle_dsc_init(&t);
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    for (int i = 0; i < 3; i++) {
        bool on = b->on & (1u << i);
        lv_color_t c = lv_color_hex(on ? 0xFFFFFF : C_GREY);
        d.color = lv_color_hex(on ? C_BTN : C_BTN_OFF);
        t.color = c;
        r.bg_color = c;
        int x = BTN_X + (i - 1) * BTN_STEP, y = BTN_Y;
        d.center.x = x;
        d.center.y = y;
        lv_draw_arc(L, &d);
        if (i == 1 && b->playing) {   // 暂停：两条竖杠
            lv_area_t a1 = {x - 13, y - 15, x - 6, y + 15}, a2 = {x + 5, y - 15, x + 12, y + 15};
            lv_draw_rect(L, &r, &a1);
            lv_draw_rect(L, &r, &a2);
        } else if (i == 1) {          // 播放：三角
            t.p[0].x = x - 8; t.p[0].y = y - 15;
            t.p[1].x = x - 8; t.p[1].y = y + 15;
            t.p[2].x = x + 17; t.p[2].y = y;
            lv_draw_triangle(L, &t);
        } else {                      // 上一首 / 下一首：三角 + 竖杠
            int sg = i == 0 ? -1 : 1;
            t.p[0].x = x - sg * 12; t.p[0].y = y - 13;
            t.p[1].x = x - sg * 12; t.p[1].y = y + 14;
            t.p[2].x = x + sg * 9; t.p[2].y = y;
            lv_draw_triangle(L, &t);
            int bar_x = x + sg * 13;
            lv_area_t a = {bar_x - 3, y - 14, bar_x + 3, y + 13};
            lv_draw_rect(L, &r, &a);
        }
    }
}

static void free_ud(lv_event_t *e)
{
    lv_free(lv_obj_get_user_data(lv_event_get_target(e)));
}

// 5×7 像素字要比 font_p5_* 的一点更粗：在右、下、右下各补画 bold px，字只会变宽变粗，不压缩。
static void px_bold_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    int b = (int)(intptr_t)lv_event_get_user_data(e);
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    lv_obj_init_draw_label_dsc(o, LV_PART_MAIN, &d);
    d.text = lv_label_get_text(o);
    lv_area_t c;
    lv_obj_get_content_coords(o, &c);
    for (int dy = 0; dy <= b; dy++)
        for (int dx = 0; dx <= b; dx++) {
            if (!dx && !dy) continue;
            lv_area_t a = c;
            lv_area_move(&a, dx, dy);
            lv_draw_label(lv_event_get_layer(e), &d, &a);
        }
}

static void px_bold_margin(lv_event_t *e)
{
    int32_t *size = lv_event_get_param(e);
    *size = LV_MAX(*size, (int)(intptr_t)lv_event_get_user_data(e) + 1);
}

static lv_obj_t *pixel_label(lv_obj_t *p, const lv_font_t *font, uint32_t color,
                             int x, int y, int scale, int bold)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_TOP_MID, x, y);
    if (scale != LV_SCALE_NONE) {
        lv_obj_set_style_transform_pivot_x(label, lv_pct(50), 0);
        lv_obj_set_style_transform_pivot_y(label, 0, 0);
        lv_obj_set_style_transform_scale(label, scale, 0);
    }
    if (bold > 0) {
        lv_obj_add_event_cb(label, px_bold_draw, LV_EVENT_DRAW_MAIN_END, (void *)(intptr_t)bold);
        lv_obj_add_event_cb(label, px_bold_margin, LV_EVENT_REFR_EXT_DRAW_SIZE, (void *)(intptr_t)bold);
        lv_obj_refresh_ext_draw_size(label);
    }
    return label;
}

// 手机端传来的歌名/歌手位图偏细时，用 1 px 叠绘补足粗体笔画，不压缩字宽。
static void track_weight_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    const track_line_t *line = lv_event_get_user_data(e);
    const void *src = lv_image_get_src(o);
    if (!src) return;
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.base.layer = lv_event_get_layer(e);
    lv_obj_init_draw_image_dsc(o, LV_PART_MAIN, &d);
    d.src = src;
    uint32_t scale = lv_image_get_scale_x(o);
    d.scale_x = d.scale_y = scale;
    d.antialias = lv_image_get_antialias(o);
    lv_image_get_pivot(o, &d.pivot);
    lv_opa_t base_opa = d.opa;
    lv_area_t base;
    lv_obj_get_coords(o, &base);
    d.opa = LV_OPA_MIX2(base_opa, scale >= 200 ? LV_OPA_COVER : LV_OPA_80);
    d.image_area = base;
    lv_area_move(&d.image_area, 1, 0);
    lv_draw_image(d.base.layer, &d, &d.image_area);
    if (line->heavy && scale >= 200) {
        d.opa = LV_OPA_MIX2(base_opa, LV_OPA_70);
        d.image_area = base;
        lv_area_move(&d.image_area, 0, 1);
        lv_draw_image(d.base.layer, &d, &d.image_area);
    }
}

static void track_draw_margin(lv_event_t *e)
{
    int32_t *size = lv_event_get_param(e);
    *size += 2;
}

static void track_create(lv_obj_t *p, track_line_t *line, const lv_font_t *font, uint32_t color)
{
    line->image = uk_timg(p, line->slot, line->y, LV_OPA_COVER);
    lv_obj_set_style_image_recolor(line->image, lv_color_hex(color), 0);
    lv_obj_add_event_cb(line->image, track_weight_draw, LV_EVENT_DRAW_MAIN, line);
    lv_obj_add_event_cb(line->image, track_draw_margin, LV_EVENT_REFR_EXT_DRAW_SIZE, NULL);
    int py = line->y;
    lv_font_glyph_dsc_t g;
    if (lv_font_get_glyph_dsc(font, &g, '-', 0)) {
        int glyph_mid = font->line_height - font->base_line - g.ofs_y - (int)g.box_h / 2;
        py = line->y + line->height / 2 - glyph_mid;
    }
    line->placeholder = uk_label(p, font, C_GREY, LV_ALIGN_TOP_MID, 0, py);
    lv_label_set_text(line->placeholder, "--");
    line->seq = -1;
    line->has_ink = false;
}

static void track_update(track_line_t *line, const ride_state_t *s)
{
    bool have_image = s->phone_connected && uk_timg_update(line->image, s);
    if (have_image && line->seq != s->img_seq[line->slot]) {
        const lv_image_dsc_t *img = lv_image_get_src(line->image);
        int top = img ? img->header.h : 0, bottom = 0;
        // 手机图块带有不定高的上下留白，按可见字形对齐。
        for (int y = 0; img && y < img->header.h; y++) {
            const uint8_t *row = img->data + y * img->header.stride;
            for (int x = 0; x < img->header.w; x++) {
                if (row[x] < 96) continue;
                if (top > y) top = y;
                bottom = y + 1;
                break;
            }
        }
        if (bottom > top) {
            // 字形由手机决定。按可见高度和可用宽度等比缩放。
            int scale = LV_MIN(256, line->height * 256 / (bottom - top));
            scale = LV_MIN(scale, TRACK_MAX_W * 256 / img->header.w);
            lv_image_set_scale(line->image, scale);
            lv_obj_set_y(line->image, line->y - (top * scale + 128) / 256);
        }
        line->has_ink = bottom > top;
        line->seq = s->img_seq[line->slot];
    }
    have_image = have_image && line->has_ink;
    uk_show(line->image, have_image);
    uk_show(line->placeholder, !have_image);
}

static void create(lv_obj_t *p)
{
    lv_label_set_text(pixel_label(p, &font_p5_32, C_CYAN, -1, 82, TITLE_SCALE, 2), "MUSIC");
    track_create(p, &s_song, &font_mb_28, 0xFFFFFF);
    track_create(p, &s_artist, &font_mb_20, 0xE7FFFF);
    s_offline = pixel_label(p, &font_p5_16, C_GREY, -3, 233, SMALL_SCALE, 1);
    lv_label_set_text(s_offline, "PHONE OFFLINE");
    s_state = pixel_label(p, &font_p5_16, C_TEXT, -3, 253, SMALL_SCALE, 1);
    s_btns = lv_obj_create(p);
    lv_obj_remove_style_all(s_btns);
    lv_obj_remove_flag(s_btns, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_btns, UK_W, UK_W);
    lv_obj_set_user_data(s_btns, lv_malloc_zeroed(sizeof(btns_t)));
    lv_obj_add_event_cb(s_btns, btns_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(s_btns, free_ud, LV_EVENT_DELETE, NULL);
    lv_label_set_text(pixel_label(p, &font_p5_16, C_TEXT, -3, 381, SMALL_SCALE, 1), "SWIPE LEFT TO RETURN");
    for (int i = 0; i < 3; i++)
        uk_dot(p, 4, i == 0 ? 0xFFFFFF : 0x4992EF, LV_ALIGN_TOP_MID, -3 + (i - 1) * 18, 416);
    ble_phone_send("T,M,Q");   // 进来先要一次状态（没连上时什么也不做）
}

// 状态行：按键回执优先（2.5 秒），圆屏自己发出的 1 没回音再显示 2.5 秒 NO RESPONSE
static int shown_ack(const ride_state_t *s)
{
    if (s->music_ack <= 0 || s->music_ack > 5) return 0;
    int64_t t = uk_now_ms - s->music_ack_ms;
    if (t < ACK_MS) return s->music_ack;
    if (s->music_ack == 1 && t < 2 * ACK_MS) return 4;
    return 0;
}

static void update(const ride_state_t *s)
{
    static const char *const fb[] = {"", "SENT", "PHONE RECEIVED", "DONE", "NO RESPONSE", "NO PLAYER"};
    s_linked = s->phone_connected;
    s_have = s->music_have;
    s_playing = s->music_playing;
    uk_show(s_offline, !s_linked);
    track_update(&s_song, s);
    track_update(&s_artist, s);
    int ack = shown_ack(s);
    if (ack) uk_anim_for(200);   // 到时收起提示
    uk_text(s_state, "%s", ack ? fb[ack] : s_linked && s_have ? (s_playing ? "PLAYING" : "PAUSED") : "NO PLAYER");
    uk_color(s_state, ack == 4 ? C_ORANGE : C_TEXT);
    s_actions = s_linked && s_have ? s->music_actions & 7 : 0;
    btns_t *b = lv_obj_get_user_data(s_btns), n = {s_actions, s_playing};
    if (b->on != n.on || b->playing != n.playing) {
        *b = n;
        lv_obj_invalidate(s_btns);
    }
}

static void set_sent(ride_state_t *s, void *ctx)
{
    s->music_ack = 1;
    s->music_ack_ms = uk_now_ms;
}

static void tap(int x, int y)
{
    if (!s_linked) return;
    int btn = -1;
    for (int i = 0; i < 3; i++) {
        int bx = BTN_X + (i - 1) * BTN_STEP;
        if ((x - bx) * (x - bx) + (y - BTN_Y) * (y - BTN_Y) <= BTN_TOUCH_R * BTN_TOUCH_R) btn = i;
    }
    char m[40];
    if (btn < 0 || !(s_actions & (1u << btn))) {   // 没点中、或手机说这个按钮不能按：只记录
        snprintf(m, sizeof m, "T,M,H,%d,%d,%d", x, y, btn);
        ble_phone_send(m);
        return;
    }
    snprintf(m, sizeof m, "T,M,%c,%d,%d,%d", "PTN"[btn], x, y, btn);
    ble_phone_send(m);
    ride_state_update(set_sent, NULL);
}

const dial_t dial_moto_music = {"music", create, update, NULL, tap, DIAL_MUSIC};
