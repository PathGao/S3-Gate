// 弹出层：盖在任何表盘上的整屏页，结束后露出原来的表盘（框架 app.c 管显示和触摸）。
//   来电：上方「INCOMING CALL」，绿色电话图标带向外扩散的波纹，名字（图片栏 2）和号码，
//         「TAP & HOLD」按住 0.2 秒接听（发 T,A），按住时绿圈外一圈白点走满，发出后「ANSWERING...」。
//   配对：「PAIRING」+ 6 位配对码；不在允许配对的时间显示红色「LOCKED」。
//   通知（S3 扩展 #SN，docs/phone-app-design.md 6.3）：表盘压暗，中间一张深色圆角卡：App 名小标签、
//         标题（图片栏 12）、正文（图片栏 13，最多 2 行），8 秒后或点一下收起。
// 优先级：配对 > 来电 > 通知（docs/operation-logic.md 7.1）。
#include "app.h"
#include "s3ext.h"
#include "uk.h"
#include <math.h>
#include <string.h>

#define C_GREEN 0x00FC00
#define C_CYAN  0x00FCFF
#define C_RED   0xF80000
#define C_GREY  0x7B7B7B
#define ICY 168   // 电话图标中心 y

static lv_obj_t *s_call, *s_icon, *s_name, *s_num, *s_big, *s_hint;
static lv_obj_t *s_pair, *s_code, *s_l1, *s_l2, *s_locked, *s_pname;
static float s_hold;
static lv_obj_t *s_pop, *s_note, *s_chip, *s_chip_t, *s_ntitle, *s_nbody, *s_napp;
static uint8_t s_shown_id, s_gone_id;    // 正在显示的通知、点掉的通知（编号 + 收到时间认一条）
static int64_t s_shown_ms, s_gone_ms = -1;

// 通知卡（画布 466×466，屏心 233）：卡 396×204，四角离屏心 222 px，在圆内
#define NOTE_W 396
#define NOTE_H 204
#define NOTE_Y 131
static const struct { const char *name; uint32_t color; } NOTE_APPS[S3_NOTE_APP_MAX + 1] = {
    {"通知", 0x5A6470}, {"微信", 0x07C160}, {"QQ", 0x12B7F5}, {"短信", 0x34C759}, {"钉钉", 0x3296FA}, {"日历", 0xFF7A45},
};

bool popup_call_active(const ride_state_t *s)
{
    return s->call_on && s->phone_connected && uk_now_ms - s->call_seen_ms < POPUP_CALL_TIMEOUT_MS;
}

bool popup_note_active(const ride_state_t *s)
{
    return s3ext_note_live(s, uk_now_ms) && !(s->note_id == s_gone_id && s->note_ms == s_gone_ms);
}

bool popup_tap(void)
{
    if (!s_note || lv_obj_has_flag(s_note, LV_OBJ_FLAG_HIDDEN) || !s_pop || lv_obj_has_flag(s_pop, LV_OBJ_FLAG_HIDDEN))
        return false;
    s_gone_id = s_shown_id;
    s_gone_ms = s_shown_ms;
    uk_show(s_pop, false);
    return true;
}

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

static uint32_t fade(uint32_t c, float k)   // k 0..1：往黑色混
{
    int r = (c >> 16) & 0xFF, g = (c >> 8) & 0xFF, b = c & 0xFF;
    return (uint32_t)(r * (1 - k)) << 16 | (uint32_t)(g * (1 - k)) << 8 | (uint32_t)(b * (1 - k));
}

// 波纹 + 绿圈 + 斜着的听筒 + 按住进度
static void icon_draw(lv_event_t *e)
{
    lv_layer_t *L = lv_event_get_layer(e);
    float cx = UK_C, cy = ICY;
    int64_t t = uk_now_ms;
    for (int k = 0; k < 2; k++) {
        float ph = fmodf(t / 1400.0f + k * 0.5f, 1.0f);
        lv_draw_arc_dsc_t d;
        lv_draw_arc_dsc_init(&d);
        d.center.x = cx;
        d.center.y = cy;
        d.radius = (uint16_t)(52 + ph * 110 + 3);
        d.width = 3;
        d.start_angle = 0;
        d.end_angle = 360;
        d.color = lv_color_hex(fade(C_GREEN, ph));
        lv_draw_arc(L, &d);
    }
    disc(L, cx, cy, 50, 0x2C3A30);
    disc(L, cx, cy, 46, C_GREEN);
    // 听筒：一段拱形圆点串当手柄，两头大点当听筒和话筒，整体转 -35°，轻轻左右晃
    float wob = ((t / 120) % 4 < 2) ? -2.5f : 2.5f, r = 26;
    float ROT = -35 * 3.14159265f / 180, cr = cosf(ROT), sr = sinf(ROT);
#define DOT(x, y, rr) disc(L, cx + wob + (x) * cr - (y) * sr, cy + (x) * sr + (y) * cr, rr, 0xFFFFFF)
    for (int a = 25; a <= 155; a += 5) {
        float rad = a * 3.14159265f / 180;
        DOT(cosf(rad) * r, -sinf(rad) * r * 0.55f + r * 0.25f, r * 0.22f);
    }
    for (int k = 0; k < 2; k++) {
        float rad = (k ? 155 : 25) * 3.14159265f / 180;
        DOT(cosf(rad) * r + (k ? -1 : 1) * r * 0.04f, -sinf(rad) * r * 0.55f + r * 0.25f + r * 0.21f, r * 0.32f);
    }
#undef DOT
    int steps = (int)(s_hold * 72);
    for (int k = 0; s_hold > 0 && k <= steps; k++) {
        float a = k * 5 * 3.14159265f / 180;
        disc(L, cx + sinf(a) * 64, cy - cosf(a) * 64, 4, 0xFFFFFF);
    }
}

static lv_obj_t *page(lv_obj_t *p)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, UK_W, UK_W);
    return o;
}

lv_obj_t *popup_create(lv_obj_t *parent)
{
    lv_obj_t *pop = page(parent);
    lv_obj_set_style_bg_color(pop, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(pop, LV_OPA_COVER, 0);

    s_call = page(pop);
    s_icon = lv_obj_create(s_call);
    lv_obj_remove_style_all(s_icon);
    lv_obj_remove_flag(s_icon, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_icon, 340, 340);
    lv_obj_set_pos(s_icon, UK_C - 170, ICY - 170);
    lv_obj_add_event_cb(s_icon, icon_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_label_set_text(uk_label(s_call, &font_px_16, C_GREEN, LV_ALIGN_TOP_MID, 0, 58), "INCOMING CALL");
    s_name = uk_timg(s_call, 2, 252, 0xFF);
    s_num = uk_label(s_call, &font_px_16, C_GREY, LV_ALIGN_TOP_MID, 0, 318);
    s_big = uk_label(s_call, &font_px_32, 0xFFFFFF, LV_ALIGN_TOP_MID, 0, 262);
    s_hint = uk_label(s_call, &font_px_16, C_GREY, LV_ALIGN_TOP_MID, 0, 392);

    s_pair = page(pop);
    lv_label_set_text(uk_label(s_pair, &font_px_24, C_CYAN, LV_ALIGN_TOP_MID, 0, 120), "PAIRING");
    s_code = uk_label(s_pair, &font_px_56, 0xFFFFFF, LV_ALIGN_TOP_MID, 0, 200);
    s_locked = uk_label(s_pair, &font_px_40, C_RED, LV_ALIGN_TOP_MID, 0, 205);
    lv_label_set_text(s_locked, "LOCKED");
    s_l1 = uk_label(s_pair, &font_px_16, C_GREY, LV_ALIGN_TOP_MID, 0, 0);
    s_l2 = uk_label(s_pair, &font_px_16, C_GREY, LV_ALIGN_TOP_MID, 0, 0);
    s_pname = uk_label(s_pair, &font_px_16, C_CYAN, LV_ALIGN_TOP_MID, 0, 372);

    // 通知卡：上沿 App 名小标签，下面标题、正文两张图（手机渲染），底部一行提示
    s_note = page(pop);
    lv_obj_t *card = uk_box(s_note, NOTE_W, NOTE_H, 28, 0x1A1F24, 0x3A444C, LV_ALIGN_TOP_MID, 0, NOTE_Y);
    (void)card;
    s_chip = uk_box(s_note, 72, 28, 14, NOTE_APPS[0].color, 0, LV_ALIGN_TOP_MID, 0, NOTE_Y + 14);
    s_chip_t = uk_label(s_chip, &font_cnb_16, 0xFFFFFF, LV_ALIGN_CENTER, 0, 0);
    s_ntitle = uk_timg(s_note, 12, NOTE_Y + 52, 0xFF);
    s_nbody = uk_timg(s_note, 13, NOTE_Y + 94, 0xC8);
    s_napp = uk_label(s_note, &font_cn_32, 0xFFFFFF, LV_ALIGN_TOP_MID, 0, NOTE_Y + 76);
    lv_label_set_text(uk_label(s_note, &font_cn_20, 0x8A949C, LV_ALIGN_TOP_MID, 0, NOTE_Y + NOTE_H - 34), "点一下关闭");

    lv_obj_add_flag(pop, LV_OBJ_FLAG_HIDDEN);
    s_pop = pop;
    return pop;
}

bool popup_update(lv_obj_t *pop, const ride_state_t *s, float hold, bool answering)
{
    bool pair = s->pair_state != 0, call = !pair && popup_call_active(s), note = !pair && !call && popup_note_active(s);
    uk_show(pop, pair || call || note);
    uk_show(s_pair, pair);
    uk_show(s_call, call);
    uk_show(s_note, note);
    // 来电、配对整屏黑底；通知只把表盘压暗，看得出还在原来的页面上
    lv_opa_t opa = note ? LV_OPA_70 : LV_OPA_COVER;
    if (lv_obj_get_style_bg_opa(pop, 0) != opa) lv_obj_set_style_bg_opa(pop, opa, 0);
    if (note) {
        s_shown_id = s->note_id;
        s_shown_ms = s->note_ms;
        int a = s->note_app <= S3_NOTE_APP_MAX ? s->note_app : 0;
        uk_text(s_chip_t, "%s", NOTE_APPS[a].name);
        uk_bg(s_chip, NOTE_APPS[a].color);
        bool title = uk_timg_update(s_ntitle, s);
        uk_timg_update(s_nbody, s);
        uk_show(s_napp, !title);   // 没有标题图：大字写 App 名
        uk_text(s_napp, "%s", NOTE_APPS[a].name);
    }
    if (pair) {
        bool locked = s->pair_state == 2;
        uk_show(s_code, !locked);
        uk_show(s_locked, locked);
        uk_text(s_code, "%06lu", (unsigned long)s->pair_code);
        uk_text(s_l1, locked ? "restart this screen," : "enter this code");
        uk_text(s_l2, locked ? "then pair within 2 min" : "on your phone");
        lv_obj_align(s_l1, LV_ALIGN_TOP_MID, 0, locked ? 290 : 295);
        lv_obj_align(s_l2, LV_ALIGN_TOP_MID, 0, locked ? 315 : 320);
        uk_text(s_pname, "%s", s->ble_name);
    } else if (call) {
        bool name = uk_timg_update(s_name, s);
        uk_show(s_num, name && s->call_num[0]);
        uk_show(s_big, !name);
        uk_text(s_num, "%s", s->call_num);
        // 号码长（>12）用小一号
        const lv_font_t *f = s->call_num[0] && strlen(s->call_num) > 12 ? &font_px_24 : &font_px_32;
        if (lv_obj_get_style_text_font(s_big, 0) != f) lv_obj_set_style_text_font(s_big, f, 0);
        uk_text(s_big, "%s", s->call_num[0] ? s->call_num : "UNKNOWN");
        uk_text(s_hint, answering ? "ANSWERING..." : "TAP & HOLD");
        uk_color(s_hint, answering ? C_GREEN : C_GREY);
        s_hold = hold;
        lv_obj_invalidate(s_icon);   // 波纹一直在动
    }
    return pair || call || note;
}
