// 导航特效（G13）：经停点 3 秒、到达终点 7 秒。说明见 fx.h、docs/operation-logic.md 10.13
#include "fx.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "uk.h"

#define WP_MS     3000
#define ARR_MS    7000
#define FRAME_MS  40      // 特效期间自己的定时器，25 帧/秒（框架 tick 是 100 ms）
#define CONF_N    44      // 彩纸片数
#define PI_F      3.14159265f

static struct {
    lv_obj_t *o;
    lv_timer_t *tm;
    int kind;
    uint32_t t0;          // lv_tick_get() 起点
    bool init;
    int64_t seen_wp, seen_arr;
    char stat[40];        // 到达时 #O 的里程和用时，没有就空
} F;

static const uint32_t CONF_C[] = {0xFF4D4D, 0xFFC531, 0x3DD68C, 0x3BA7FF, 0xB566FF, 0xFFFFFF};

// 固定种子的伪随机：同一片彩纸每帧算出来一样，不用存状态
static float rnd(uint32_t i, uint32_t k)
{
    uint32_t x = i * 2654435761u ^ (k + 1) * 40503u;
    x ^= x >> 15;
    x *= 2246822519u;
    x ^= x >> 13;
    return (x & 0xFFFF) / 65535.0f;
}

static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static float ease_out(float t) { t = clamp01(t); return 1 - (1 - t) * (1 - t) * (1 - t); }
// 弹出：先冲过头一点再回来
static float ease_back(float t)
{
    t = clamp01(t);
    const float c = 1.7f;
    return 1 + (c + 1) * powf(t - 1, 3) + c * powf(t - 1, 2);
}

static void circle(lv_layer_t *L, int cx, int cy, int r, uint32_t c, lv_opa_t opa)
{
    if (r <= 0 || opa <= LV_OPA_MIN) return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_color = lv_color_hex(c);
    d.bg_opa = opa;
    lv_area_t a = {cx - r, cy - r, cx + r, cy + r};
    lv_draw_rect(L, &d, &a);
}

static void ring(lv_layer_t *L, int cx, int cy, int r, int w, uint32_t c, lv_opa_t opa)
{
    if (r <= 0 || opa <= LV_OPA_MIN) return;
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = cx;
    d.center.y = cy;
    d.radius = r;
    d.width = w;
    d.start_angle = 0;
    d.end_angle = 360;
    d.color = lv_color_hex(c);
    d.opa = opa;
    lv_draw_arc(L, &d);
}

static void line(lv_layer_t *L, float x1, float y1, float x2, float y2, int w, uint32_t c, lv_opa_t opa, bool round)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1.x = x1;
    d.p1.y = y1;
    d.p2.x = x2;
    d.p2.y = y2;
    d.width = w;
    d.color = lv_color_hex(c);
    d.opa = opa;
    d.round_start = d.round_end = round;
    lv_draw_line(L, &d);
}

static void text(lv_layer_t *L, const lv_font_t *f, const char *s, int x0, int y, uint32_t c, lv_opa_t opa)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = f;
    d.color = lv_color_hex(c);
    d.opa = opa;
    d.align = LV_TEXT_ALIGN_CENTER;
    d.text = s;
    d.text_local = 1;
    lv_area_t a = {x0, y, x0 + UK_W - 1, y + f->line_height};
    lv_draw_label(L, &d, &a);
}

// 文字下面垫一块深色胶囊，在什么表盘上都看得清
static void caption(lv_layer_t *L, int x0, int y0, const lv_font_t *f, const char *s, uint32_t fg, lv_opa_t opa)
{
    lv_point_t sz;
    lv_text_get_size(&sz, s, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int w = sz.x + 36, h = f->line_height + 12;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = h / 2;
    d.bg_color = lv_color_hex(0x101418);
    d.bg_opa = opa;   // 实底：字后面不透出表盘的字
    lv_area_t a = {x0 + UK_C - w / 2, y0, x0 + UK_C - w / 2 + w - 1, y0 + h - 1};
    lv_draw_rect(L, &d, &a);
    text(L, f, s, x0, y0 + 6, fg, opa);
}

// 经停点：三圈绿环往外扩，打勾圆章弹出来，下面一行字
static void draw_wp(lv_layer_t *L, int x0, int y0, int ms)
{
    float out = 1 - clamp01((ms - (WP_MS - 400)) / 400.0f);   // 最后 0.4 秒淡出
    int cx = x0 + UK_C, cy = y0 + 200;
    circle(L, x0 + UK_C, y0 + UK_C, UK_C, 0x000000, (lv_opa_t)(110 * out * clamp01(ms / 200.0f)));
    for (int i = 0; i < 3; i++) {
        float t = (ms - i * 380) / 1300.0f;
        if (t < 0 || t > 1) continue;
        ring(L, cx, cy, (int)(56 + 170 * ease_out(t)), 6, 0x2BD46A, (lv_opa_t)(230 * (1 - t) * out));
    }
    float s = ease_back(ms / 380.0f);
    int r = (int)(54 * s);
    circle(L, cx, cy, r + 4, 0xFFFFFF, (lv_opa_t)(255 * out));
    circle(L, cx, cy, r, 0x1FA855, (lv_opa_t)(255 * out));
    // 勾：两笔，0.3 秒到 0.7 秒之间画出来
    float k = clamp01((ms - 300) / 400.0f);
    float ax = cx - 24 * s, ay = cy + 2 * s, bx = cx - 7 * s, by = cy + 19 * s, ex = cx + 26 * s, ey = cy - 17 * s;
    if (k > 0) {
        float k1 = clamp01(k / 0.4f), k2 = clamp01((k - 0.4f) / 0.6f);
        line(L, ax, ay, ax + (bx - ax) * k1, ay + (by - ay) * k1, 11, 0xFFFFFF, (lv_opa_t)(255 * out), true);
        if (k2 > 0) line(L, bx, by, bx + (ex - bx) * k2, by + (ey - by) * k2, 11, 0xFFFFFF, (lv_opa_t)(255 * out), true);
    }
    float tt = clamp01((ms - 250) / 300.0f);
    caption(L, x0, y0 + 286 + (int)(16 * (1 - ease_out(tt))), &font_cnb_32, "到达经停点", 0xFFFFFF, (lv_opa_t)(255 * tt * out));
}

// 方格旗：6×4 格，每列随时间上下摆一点，像在风里飘
static void flag(lv_layer_t *L, int px, int py, float s, float ph, lv_opa_t opa)
{
    const int cols = 6, rows = 4;
    float cw = 15 * s, chh = 15 * s;
    line(L, px, py - 4 * s, px, py + 112 * s, (int)(6 * s) | 1, 0xE8E8E8, opa, true);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_opa = opa;
    for (int c = 0; c < cols; c++) {
        float dy = sinf(ph + c * 0.8f) * 4 * s * c / cols;
        for (int r = 0; r < rows; r++) {
            d.bg_color = lv_color_hex((r + c) & 1 ? 0x111111 : 0xFFFFFF);
            lv_area_t a = {(int)(px + 3 * s + c * cw), (int)(py + r * chh + dy), (int)(px + 3 * s + (c + 1) * cw) - 1,
                           (int)(py + (r + 1) * chh + dy) - 1};
            lv_draw_rect(L, &d, &a);
        }
    }
}

// 到达：彩纸从上往下飘（左右摆、翻面时变窄），中间方格旗和「已到达目的地」
static void draw_arr(lv_layer_t *L, int x0, int y0, int ms)
{
    float out = 1 - clamp01((ms - (ARR_MS - 500)) / 500.0f);
    circle(L, x0 + UK_C, y0 + UK_C, UK_C, 0x000000, (lv_opa_t)(150 * out * clamp01(ms / 300.0f)));
    float t = ms / 1000.0f;
    for (int i = 0; i < CONF_N; i++) {
        // 一片纸走过的路 = 起点（屏幕上方 0–520 px）+ 速度 × 时间，落出底边就从顶上再来；最后 1.5 秒不再补新的一轮
        const float span = UK_W + 80;
        float vy = 120 + 110 * rnd(i, 1), path = -520 * rnd(i, 2) + vy * t;
        if (path < 0) continue;
        int lap = (int)(path / span);
        if (lap > 0 && lap > (int)((-520 * rnd(i, 2) + vy * (ARR_MS - 1500) / 1000.0f) / span)) continue;
        float y = fmodf(path, span) - 40;
        float x = 30 + 406 * rnd(i, 3) + sinf(t * (2 + 2 * rnd(i, 4)) + 6 * rnd(i, 5)) * (10 + 15 * rnd(i, 6));
        float a = t * (3 + 5 * rnd(i, 7)) + 6 * rnd(i, 8);
        float len = 7 * fabsf(cosf(t * (4 + 4 * rnd(i, 9)))) + 2;   // 翻面
        float dx = cosf(a) * len, dy = sinf(a) * len;
        uint32_t c = CONF_C[i % (sizeof CONF_C / sizeof CONF_C[0])];
        line(L, x0 + x - dx, y0 + y - dy, x0 + x + dx, y0 + y + dy, 7, c, (lv_opa_t)(255 * out), false);
    }
    float s = ease_back(ms / 450.0f);
    if (s > 0.05f) flag(L, x0 + UK_C - (int)(48 * s), y0 + 110 + (int)(20 * (1 - s)), s, t * 6, (lv_opa_t)(255 * out));
    float tt = clamp01((ms - 300) / 400.0f);
    caption(L, x0, y0 + 262 + (int)(16 * (1 - ease_out(tt))), &font_cnb_32, "已到达目的地", 0xFFFFFF, (lv_opa_t)(255 * tt * out));
    if (F.stat[0]) {
        float t2 = clamp01((ms - 700) / 400.0f);
        text(L, &font_cn_24, F.stat, x0, y0 + 322, 0xE6E6E6, (lv_opa_t)(255 * t2 * out));
    }
}

static void fx_draw(lv_event_t *e)
{
    lv_layer_t *L = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    int ms = (int)lv_tick_elaps(F.t0);   // 下面有 ms - 常数，要有符号
    if (F.kind == FX_WAYPOINT) draw_wp(L, a.x1, a.y1, ms);
    else if (F.kind == FX_ARRIVE) draw_arr(L, a.x1, a.y1, ms);
}

static void fx_stop(void)
{
    if (F.tm) lv_timer_delete(F.tm);
    F.tm = NULL;
    lv_obj_t *o = F.o;
    F.o = NULL;
    F.kind = FX_NONE;
    if (o) lv_obj_delete(o);
}

static void fx_frame(lv_timer_t *t)
{
    (void)t;
    uint32_t dur = F.kind == FX_ARRIVE ? ARR_MS : WP_MS;
    if (!F.o || lv_tick_elaps(F.t0) >= dur) {
        fx_stop();
        return;
    }
    lv_obj_invalidate(F.o);
}

// 表盘容器删掉时特效对象跟着没了：只清指针和定时器
static void fx_deleted(lv_event_t *e)
{
    if (lv_event_get_target(e) != F.o) return;
    F.o = NULL;
    F.kind = FX_NONE;
    if (F.tm) lv_timer_delete(F.tm);
    F.tm = NULL;
}

static void stat_text(const ride_state_t *s)
{
    F.stat[0] = 0;
    if (!s->stat_ms) return;
    char km[16] = "";
    if (s->stat_m >= 0) snprintf(km, sizeof km, "%d.%d km", s->stat_m / 1000, s->stat_m % 1000 / 100);
    if (s->stat_min >= 0) snprintf(F.stat, sizeof F.stat, "%s%s%d 分钟", km, km[0] ? "    " : "", s->stat_min);
    else snprintf(F.stat, sizeof F.stat, "%s", km);
}

bool fx_active(void) { return F.o != NULL; }

void fx_start(lv_obj_t *box, int kind, const ride_state_t *s)
{
    fx_stop();
    F.kind = kind;
    F.t0 = lv_tick_get();
    stat_text(s);
    F.o = lv_obj_create(box);
    lv_obj_remove_style_all(F.o);
    lv_obj_remove_flag(F.o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(F.o, UK_W, UK_W);
    lv_obj_add_event_cb(F.o, fx_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(F.o, fx_deleted, LV_EVENT_DELETE, NULL);
    F.tm = lv_timer_create(fx_frame, FRAME_MS, NULL);
    // 表盘这段时间每拍都 update：地图叠加、抬头元素按 fx_active 藏起来，放完再自己出来
    uk_anim_for((kind == FX_ARRIVE ? ARR_MS : WP_MS) + 300);
}

void fx_tick(const ride_state_t *s, lv_obj_t *box, bool own_arrive)
{
    if (!F.init) {   // 开机时已有的时间戳不算新事件
        F.init = true;
        F.seen_wp = s->wp_ms;
        F.seen_arr = s->arrive_ms;
        return;
    }
    if (F.kind == FX_ARRIVE) stat_text(s);   // #O 常在到达之后才到，到了就补上那一行
    if (s->arrive_ms != F.seen_arr) {
        F.seen_arr = s->arrive_ms;
        if (s->arrive_ms && uk_now_ms - s->arrive_ms < 1000 && !own_arrive && box) fx_start(box, FX_ARRIVE, s);
    }
    if (s->wp_ms != F.seen_wp) {
        F.seen_wp = s->wp_ms;
        // 到达特效正在放时不打断它
        if (s->wp_ms && uk_now_ms - s->wp_ms < 1000 && !own_arrive && box && F.kind != FX_ARRIVE) fx_start(box, FX_WAYPOINT, s);
    }
}
