#include "uk.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RAD(d) ((d) * 3.14159265f / 180.0f)
#define DEG(r) ((r) * 180.0f / 3.14159265f)

// ================= 文字 =================

lv_obj_t *uk_label(lv_obj_t *p, const lv_font_t *f, uint32_t color, lv_align_t align, int x, int y)
{
    lv_obj_t *l = lv_label_create(p);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(l, "");
    lv_obj_align(l, align, x, y);
    return l;
}

void uk_text(lv_obj_t *l, const char *fmt, ...)
{
    char buf[64];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (strcmp(lv_label_get_text(l), buf) != 0) lv_label_set_text(l, buf);
}

void uk_color(lv_obj_t *l, uint32_t color)
{
    lv_color_t c = lv_color_hex(color);
    if (!lv_color_eq(lv_obj_get_style_text_color(l, 0), c)) lv_obj_set_style_text_color(l, c, 0);
}

void uk_show(lv_obj_t *o, bool show)
{
    if (show == lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) {
        if (show) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    }
}

lv_obj_t *uk_numunit(lv_obj_t *p, const lv_font_t *fnum, const lv_font_t *funit, uint32_t c, uint32_t cunit,
                     lv_align_t align, int x, int y)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(o, 6, 0);
    lv_obj_align(o, align, x, y);
    lv_obj_t *n = uk_label(o, fnum, c, LV_ALIGN_DEFAULT, 0, 0);
    lv_obj_t *u = uk_label(o, funit, cunit, LV_ALIGN_DEFAULT, 0, 0);
    // 弹性布局按盒子底边对齐，补上两种字体基线以下高度的差，让单位和数字的基线齐平
    int d = fnum->base_line - funit->base_line;
    lv_obj_set_style_pad_bottom(u, d > 0 ? d : 0, 0);
    (void)n;
    return o;
}

void uk_numunit_set(lv_obj_t *nu, const char *num, const char *unit)
{
    uk_text(lv_obj_get_child(nu, 0), "%s", num);
    uk_text(lv_obj_get_child(nu, 1), "%s", unit);
}

lv_obj_t *uk_dot(lv_obj_t *p, int r, uint32_t c, lv_align_t align, int x, int y)
{
    return uk_box(p, 2 * r, 2 * r, LV_RADIUS_CIRCLE, c, 0, align, x, y);
}

// 心形 = 两个半径 5 的圆（圆心 (5,5)、(13,5)）+ 中心 (9,7) 的菱形（12×12 方块转 45°），和原来拼的形状一样。
// 每像素 4×4 采样算覆盖率，只算一次，所有表盘共用一份
#define HEART_W 18
#define HEART_H 17
static bool heart_in(float x, float y)
{
    float a = (x - 5) * (x - 5) + (y - 5) * (y - 5), b = (x - 13) * (x - 13) + (y - 5) * (y - 5);
    return a <= 25 || b <= 25 || fabsf(x - 9) + fabsf(y - 7) <= 8.49f;
}

lv_obj_t *uk_heart(lv_obj_t *p, uint32_t c)
{
    static uint8_t px[HEART_W * HEART_H];
    static lv_image_dsc_t dsc;
    if (!dsc.data) {
        for (int y = 0; y < HEART_H; y++)
            for (int x = 0; x < HEART_W; x++) {
                int n = 0;
                for (int sy = 0; sy < 4; sy++)
                    for (int sx = 0; sx < 4; sx++) n += heart_in(x + (sx + 0.5f) / 4, y + (sy + 0.5f) / 4);
                px[y * HEART_W + x] = (uint8_t)(n * 255 / 16);
            }
        dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        dsc.header.cf = LV_COLOR_FORMAT_A8;
        dsc.header.w = HEART_W;
        dsc.header.h = HEART_H;
        dsc.header.stride = HEART_W;
        dsc.data_size = sizeof px;
        dsc.data = px;
    }
    lv_obj_t *img = lv_image_create(p);
    lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
    lv_image_set_src(img, &dsc);
    lv_obj_set_style_image_recolor(img, lv_color_hex(c), 0);
    lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
    return img;
}

lv_obj_t *uk_box(lv_obj_t *p, int w, int h, int radius, uint32_t bg, uint32_t border, lv_align_t align, int x, int y)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    if (border) {
        lv_obj_set_style_border_color(o, lv_color_hex(border), 0);
        lv_obj_set_style_border_width(o, 2, 0);
    }
    lv_obj_align(o, align, x, y);
    return o;
}

void uk_bg(lv_obj_t *o, uint32_t c)
{
    lv_color_t cc = lv_color_hex(c);
    if (!lv_color_eq(lv_obj_get_style_bg_color(o, 0), cc)) lv_obj_set_style_bg_color(o, cc, 0);
}

lv_obj_t *uk_alert(lv_obj_t *p, const lv_font_t *f, int y)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, UK_W, UK_W);
    lv_obj_center(o);
    uk_arc(o, 232, 10, 0, 360, 0xF02020, 0xF02020);
    uk_label(o, f, 0xF02020, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    return o;
}

void uk_alert_set(lv_obj_t *a, const char *msg)
{
    uk_show(a, msg != NULL);
    if (msg) uk_text(lv_obj_get_child(a, 1), "%s", msg);
}

// ================= 圆弧 =================

lv_obj_t *uk_arc(lv_obj_t *p, int r, int w, int start, int sweep, uint32_t bg, uint32_t fg)
{
    lv_obj_t *a = lv_arc_create(p);
    lv_obj_remove_style(a, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_pad_all(a, 0, 0);
    lv_obj_set_size(a, 2 * r, 2 * r);
    lv_obj_center(a);
    lv_arc_set_rotation(a, start);
    lv_arc_set_bg_angles(a, 0, sweep);
    lv_arc_set_range(a, 0, 1000);
    lv_arc_set_value(a, 0);
    lv_obj_set_style_arc_width(a, w, LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, w, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(a, lv_color_hex(bg), LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, lv_color_hex(fg), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(a, bg == 0 ? LV_OPA_TRANSP : LV_OPA_COVER, LV_PART_MAIN);
    return a;
}

void uk_arc_set(lv_obj_t *arc, int permille)
{
    if (permille < 0) permille = 0;
    if (permille > 1000) permille = 1000;
    if (lv_arc_get_value(arc) != permille) lv_arc_set_value(arc, permille);
}

void uk_arc_color(lv_obj_t *arc, uint32_t fg)
{
    lv_color_t c = lv_color_hex(fg);
    if (!lv_color_eq(lv_obj_get_style_arc_color(arc, LV_PART_INDICATOR), c))
        lv_obj_set_style_arc_color(arc, c, LV_PART_INDICATOR);
}

// ================= 自绘对象的公共部分 =================

// 一个全屏、不可点的透明对象，画图交给 cb，参数放 user_data，删对象时释放
static lv_obj_t *custom_obj(lv_obj_t *p, int w, int h, lv_event_cb_t cb, size_t data_size)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, w, h);
    lv_obj_center(o);
    void *d = lv_malloc_zeroed(data_size);
    lv_obj_set_user_data(o, d);
    lv_obj_add_event_cb(o, cb, LV_EVENT_DRAW_MAIN, NULL);
    return o;
}

static void free_user_data(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_free(lv_obj_get_user_data(o));
    lv_obj_set_user_data(o, NULL);
}

static void center_of(lv_obj_t *o, float *cx, float *cy)
{
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    *cx = (a.x1 + a.x2 + 1) / 2.0f;
    *cy = (a.y1 + a.y2 + 1) / 2.0f;
}

static void line(lv_layer_t *layer, float x1, float y1, float x2, float y2, float w, uint32_t c, bool round)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1.x = (int32_t)lroundf(x1);
    d.p1.y = (int32_t)lroundf(y1);
    d.p2.x = (int32_t)lroundf(x2);
    d.p2.y = (int32_t)lroundf(y2);
    d.width = (int32_t)lroundf(w);
    if (d.width < 1) d.width = 1;
    d.color = lv_color_hex(c);
    d.round_start = round;
    d.round_end = round;
    lv_draw_line(layer, &d);
}

static void arc(lv_layer_t *layer, float cx, float cy, int r, int w, int a0, int a1, uint32_t c)
{
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = (int32_t)lroundf(cx);
    d.center.y = (int32_t)lroundf(cy);
    d.radius = r;
    d.width = w;
    d.start_angle = a0;
    d.end_angle = a1;
    d.color = lv_color_hex(c);
    lv_draw_arc(layer, &d);
}

// ================= 刻度 =================

typedef struct {
    int r, start, sweep, n, major_every, len, len_major, w, w_major, red_from;
    uint32_t c, c_major, red;
} ticks_t;

static void ticks_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    ticks_t *t = lv_obj_get_user_data(o);
    lv_layer_t *layer = lv_event_get_layer(e);
    float cx, cy;
    center_of(o, &cx, &cy);
    for (int i = 0; i <= t->n; i++) {
        bool major = t->major_every > 0 && i % t->major_every == 0;
        float a = RAD(t->start + (float)t->sweep * i / t->n);
        float len = major ? t->len_major : t->len;
        float r0 = t->r - len, r1 = t->r;
        uint32_t c = major ? t->c_major : t->c;
        if (t->red_from >= 0 && i >= t->red_from) c = t->red;
        line(layer, cx + r0 * cosf(a), cy + r0 * sinf(a), cx + r1 * cosf(a), cy + r1 * sinf(a),
             major ? t->w_major : t->w, c, false);
    }
}

lv_obj_t *uk_ticks(lv_obj_t *p, int r, int start, int sweep, int n, int major_every,
                   int len, int len_major, int w, int w_major, uint32_t c, uint32_t c_major,
                   int red_from, uint32_t red)
{
    lv_obj_t *o = custom_obj(p, 2 * r + 4, 2 * r + 4, ticks_draw, sizeof(ticks_t));
    lv_obj_add_event_cb(o, free_user_data, LV_EVENT_DELETE, NULL);
    ticks_t *t = lv_obj_get_user_data(o);
    *t = (ticks_t){r, start, sweep, n, major_every, len, len_major, w, w_major, red_from, c, c_major, red};
    return o;
}

void uk_ring_labels(lv_obj_t *p, int r, int start, int sweep, const char *const *txt, int n,
                    const lv_font_t *f, uint32_t c)
{
    for (int i = 0; i < n; i++) {
        float a = RAD(start + (n > 1 ? (float)sweep * i / (n - 1) : 0));
        lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_CENTER, (int)lroundf(r * cosf(a)), (int)lroundf(r * sinf(a)));
        lv_label_set_text(l, txt[i]);
    }
}

// ================= 分段环 =================

typedef struct {
    int r, w, start, sweep, n, gap, lit;
    uint32_t on, off;
    uint32_t colors[48];
} segs_t;

static void segs_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    segs_t *s = lv_obj_get_user_data(o);
    lv_layer_t *layer = lv_event_get_layer(e);
    float cx, cy;
    center_of(o, &cx, &cy);
    float step = (float)s->sweep / s->n;
    for (int i = 0; i < s->n; i++) {
        int a0 = (int)lroundf(s->start + step * i + s->gap / 2.0f);
        int a1 = (int)lroundf(s->start + step * (i + 1) - s->gap / 2.0f);
        uint32_t c = i < s->lit ? s->colors[i] : s->off;
        arc(layer, cx, cy, s->r, s->w, a0, a1, c);
    }
}

lv_obj_t *uk_segs(lv_obj_t *p, int r, int w, int start, int sweep, int n, int gap_deg)
{
    if (n > 48) n = 48;
    lv_obj_t *o = custom_obj(p, 2 * r + 2, 2 * r + 2, segs_draw, sizeof(segs_t));
    lv_obj_add_event_cb(o, free_user_data, LV_EVENT_DELETE, NULL);
    segs_t *s = lv_obj_get_user_data(o);
    s->r = r; s->w = w; s->start = start; s->sweep = sweep; s->n = n; s->gap = gap_deg;
    s->lit = -1;
    return o;
}

void uk_segs_set(lv_obj_t *o, int lit, const uint32_t *colors, uint32_t on, uint32_t off)
{
    segs_t *s = lv_obj_get_user_data(o);
    if (lit < 0) lit = 0;
    if (lit > s->n) lit = s->n;
    bool changed = lit != s->lit || off != s->off;
    for (int i = 0; i < s->n; i++) {
        uint32_t c = colors ? colors[i] : on;
        if (c != s->colors[i]) { s->colors[i] = c; changed = true; }
    }
    s->lit = lit;
    s->off = off;
    if (changed) lv_obj_invalidate(o);
}

// ================= 导航箭头 =================
// 在局部坐标构形（长度单位：默认杆宽 24 = 1），随后等比缩放进框。
// 形状比例：
// 90° 直角折（杆顶和横臂顶平齐），45° 大半径圆弧，掉头圆顶（中心线半径 1.43 杆宽），
// 箭头头宽 2.75、长 2.0 杆宽。135° 用小半径回勾。
// 同一个箭头的所有方向按同一个缩放比例画，换方向时杆宽、箭头头大小都不变（style.fit_each 关掉这一条）。
// 画法：所有图元按有向距离场光栅化进一张 A8 遮罩（每种颜色一张），再按颜色重着色贴上去。
// 直杆、圆弧、三角形在同一张遮罩里取并集，接口处没有接缝，左右镜像逐像素对称。
const uk_arrow_style_t uk_arrow_default_style = {
    .root = true, .root_k = 1, .arm_k = 1, .bend = UK_ARROW_CORNER, .radius = 0,
    .head = UK_ARROW_TRIANGLE, .head_width = 2.75f, .head_length = 2.0f,
    .u_radius = 0, .u_root = 3.2f, .u_exit = 1.2f,
    .arrive_ring = 0.48f, .arrive_dot = 0.23f,
    .preview_root = 1.55f, .preview_arm = 0.76f,
};

// 各档长度（杆宽为单位）：根部 = 折点到杆底，末段 = 折点到箭头头底边。直行只有末段。
// 45° 的末段是圆弧之后的直段。高德图标的根部伸出图标下沿（被裁掉），这里截短到各档总高约 4.5～5 杆宽，
// 横臂、箭头头照高德
static const float TURN_ROOT[4] = {0, 0.8f, 3.1f, 4.0f};
static const float TURN_ARM[4] = {2.5f, 0.3f, 1.65f, 2.6f};
#define TURN45_R 2.0f      // 45° 圆弧中心线半径
#define HOOK_R   0.9f      // 135° 回勾的圆弧中心线半径

static float turn_len(const float *t, float deg)
{
    int k = (int)lroundf(fabsf(deg) / 45);
    return t[k > 3 ? 3 : k];
}

enum { ARROW_LINE, ARROW_TRI, ARROW_DISC, ARROW_RING, ARROW_ARC };

typedef struct {
    uint8_t t;
    bool faint;         // 半透明（环岛的细环）
    float p[6];
    float w;            // 线宽；圆盘时是半径
    uint32_t c;
} prim_t;

#define PRIM_MAX 16
#define ARROW_FAINT_OPA LV_OPA_40

typedef struct {
    uint8_t *buf;
    lv_image_dsc_t img;
    int x, y;            // 遮罩左上角相对框左上角
    uint32_t c;
    lv_opa_t opa;
} arrow_mask_t;

typedef struct {
    uk_arw_t kind;
    int deg;
    uint32_t c, c2;
    float line_k;
    uk_arrow_style_t style;
    int n;
    prim_t prim[PRIM_MAX];
    float env_w, env_h;   // 同一样式下各方向外框的最大宽、高（统一缩放用）；0 = 各画各的
    // 像素对齐：缩放定了以后（snap_s = 每局部单位多少像素）重建一次形状，把竖杆底端、箭头头底边、掉头两腿
    // 挪到像素边上，边缘不出半透明的一列。snap_lat：杆中线所在格点（0 或 0.5）。0 = 不对齐（量外框时）
    float snap_s, snap_lat;
    // 遮罩缓存：形状、框大小没变就直接贴
    uint32_t ver, mask_ver;
    int mask_w, mask_h, nmask;
    arrow_mask_t mask[4];
} arrow_t;

static prim_t *p_add(arrow_t *a, uint8_t t, uint32_t c)
{
    if (a->n >= PRIM_MAX) return NULL;
    prim_t *p = &a->prim[a->n++];
    *p = (prim_t){.t = t, .c = c};
    return p;
}

static void p_line(arrow_t *a, float x1, float y1, float x2, float y2, float w, uint32_t c)
{
    if (hypotf(x2 - x1, y2 - y1) < 0.001f) return;
    prim_t *p = p_add(a, ARROW_LINE, c);
    if (p) { p->p[0] = x1; p->p[1] = y1; p->p[2] = x2; p->p[3] = y2; p->w = w; }
}

static void p_tri(arrow_t *a, float x1, float y1, float x2, float y2, float x3, float y3, uint32_t c)
{
    prim_t *p = p_add(a, ARROW_TRI, c);
    if (p) { p->p[0] = x1; p->p[1] = y1; p->p[2] = x2; p->p[3] = y2; p->p[4] = x3; p->p[5] = y3; }
}

static void p_disc(arrow_t *a, float x, float y, float r, uint32_t c)
{
    prim_t *p = p_add(a, ARROW_DISC, c);
    if (p) { p->p[0] = x; p->p[1] = y; p->w = r; }
}

typedef struct { float x, y; } arrow_point_t;

// 中线坐标对齐到格点，边线坐标对齐到像素边（局部坐标，原点在格点上）
static float snap_c(const arrow_t *a, float v)
{
    return a->snap_s > 0 ? roundf(v * a->snap_s) / a->snap_s : v;
}
static float snap_e(const arrow_t *a, float v)
{
    if (a->snap_s <= 0) return v;
    return (roundf(v * a->snap_s - a->snap_lat) + a->snap_lat) / a->snap_s;
}
// 横平竖直的箭头头：底边落在像素边上
static arrow_point_t snap_base(const arrow_t *a, arrow_point_t b, arrow_point_t d)
{
    if (fabsf(d.x) < 1e-3f) b.y = snap_e(a, b.y);
    if (fabsf(d.y) < 1e-3f) b.x = snap_e(a, b.x);
    return b;
}

static arrow_point_t along(arrow_point_t p, arrow_point_t d, float t)
{
    return (arrow_point_t){p.x + d.x * t, p.y + d.y * t};
}

static void stroke(arrow_t *a, arrow_point_t p, arrow_point_t q, float w, uint32_t c)
{
    p_line(a, p.x, p.y, q.x, q.y, w, c);
}

static void arrow_arc(arrow_t *a, arrow_point_t center, float radius, float w,
                      float start, float end, uint32_t c)
{
    prim_t *p = p_add(a, ARROW_ARC, c);
    if (p) { p->p[0] = center.x; p->p[1] = center.y; p->p[2] = radius; p->p[3] = start; p->p[4] = end; p->w = w; }
}

static void arrow_head(arrow_t *a, arrow_point_t base, arrow_point_t d, float w, uint32_t c)
{
    const uk_arrow_style_t *s = &a->style;
    arrow_point_t normal = {-d.y, d.x};
    float half = w * s->head_width / 2;
    float length = w * s->head_length;
    arrow_point_t left = along(base, normal, -half);
    arrow_point_t right = along(base, normal, half);
    arrow_point_t tip = along(base, d, length);
    if (s->head == UK_ARROW_OPEN_V) {
        float pen = w * (s->head_pen > 0 ? s->head_pen : 0.62f);
        stroke(a, left, tip, pen, c);
        stroke(a, right, tip, pen, c);
        p_disc(a, tip.x, tip.y, pen / 2, c);
        if (s->head_round) {
            p_disc(a, left.x, left.y, pen / 2, c);
            p_disc(a, right.x, right.y, pen / 2, c);
        }
    } else if (s->head == UK_ARROW_PIXEL) {
        const int steps = 5;
        float step = length / steps;
        for (int i = 0; i < steps; ++i) {
            arrow_point_t start = along(base, d, i * step - w * 0.1f);
            arrow_point_t end = along(base, d, (i + 1) * step);
            stroke(a, start, end, 2 * half * (steps - i) / steps, c);
        }
    } else {
        p_tri(a, tip.x, tip.y, left.x, left.y, right.x, right.y, c);
    }
}

// 杆伸进箭头头多少（杆宽为单位）。开口 V 形要伸到叉臂交点。三角头：斜着的头底边上，像素中心离底边最远
// 0.7 px，杆只伸 0.12 杆宽时细杆盖不满，会透出一道缝。所以尽量往里伸，杆的两角离三角形两腰留 0.2 杆宽；
// 头比杆窄不多时（定位针）只伸 0.12，免得杆从头两侧露出来
static float head_overlap(const uk_arrow_style_t *s)
{
    if (s->head == UK_ARROW_OPEN_V) return fmaxf(0.12f, s->head_length - 0.55f);
    if (s->head != UK_ARROW_TRIANGLE || s->head_width < 1.2f) return 0.12f;
    return fmaxf(0.12f, fminf(1.0f, s->head_length * (1 - 1 / s->head_width) - 0.2f));
}

// 箭头头底边半宽（开口 V 形算上叉臂粗细）
static float head_half(const uk_arrow_style_t *s, float w)
{
    float pen = s->head == UK_ARROW_OPEN_V ? w * (s->head_pen > 0 ? s->head_pen : 0.62f) / 2 : 0;
    return w * s->head_width / 2 + pen;
}

// 掉头圆顶的中心线半径（单位杆宽）：高德 1.43。头太宽时放大到头底边离根部杆边还有 0.3 倍杆宽
static float u_radius(const uk_arrow_style_t *s, float w)
{
    if (s->u_radius > 0) return s->u_radius;
    return fmaxf(fmaxf(1.43f, s->radius), (head_half(s, w) / w + 0.8f) / 2);
}

static void turn_path(arrow_t *a, float deg, float w, float root, float arm, uint32_t end_color)
{
    const uk_arrow_style_t *s = &a->style;
    float angle = RAD(deg), sign = deg < 0 ? -1 : 1, ad = fabsf(deg);
    arrow_point_t d = {sinf(angle), -cosf(angle)};
    arrow_point_t o = {0, 0};
    arrow_point_t start = o;     // 末段从这里出发
    // 平头对平头拼接时，正好落在接线上的像素两边各只盖一半（遮罩取最大值不是相加），会透出一道缝。
    // 所以每段都伸进下一段 join 再接
    float join = 0.1f * w;
    arrow_point_t top = {0, -join};
    root = root > 0 ? snap_e(a, root) : root;
    if (s->round_cap && root > 0) p_disc(a, 0, root, w / 2, a->c);
    if (root <= 0) {
        // 没有根部（直行、定位针）：只有末段
    } else if (ad < 1) {
        stroke(a, (arrow_point_t){0, root}, top, w, a->c);
    } else if (ad < 67.5f || ad > 112.5f) {
        // 45°：大半径圆弧；135°：小半径回勾
        float r = (ad < 67.5f ? TURN45_R : HOOK_R) * w;
        stroke(a, (arrow_point_t){0, root}, top, w, a->c);
        arrow_arc(a, (arrow_point_t){sign * r, 0}, r, w,
                  deg < 0 ? 360 + deg : 180, deg < 0 ? 360 : 180 + deg, end_color);
        start = (arrow_point_t){sign * r - sign * r * cosf(angle), -fabsf(r * sinf(angle))};   // 圆弧终点
        // 圆弧两端各垫一个半杆宽的圆盘：圆盘整个落在圆弧带里，不改外形，只把弧和直杆的接线垫实
        p_disc(a, start.x, start.y, w / 2, end_color);
        if (a->c == end_color) p_disc(a, 0, 0, w / 2, end_color);
        start = along(start, d, -join);
    } else {
        // 直角：竖杆顶和横臂顶平齐，外角是方角
        stroke(a, (arrow_point_t){0, root}, (arrow_point_t){0, -w / 2}, w, a->c);
        start = along(o, d, -w / 2);
    }
    arrow_point_t base = snap_base(a, along(start, d, arm), d);
    stroke(a, start, along(base, d, head_overlap(s) * w), w, end_color);
    arrow_head(a, base, d, w, end_color);
}

// 环岛（高德比例）：粗弧中心线半径、细环宽、进口直杆伸出圆环外沿的长度、出口直杆伸出外沿的长度（杆宽为单位），
// 箭头头相对普通转向的大小，掉头时进出口直杆离圆心的横向偏移（相对半径）
#define RING_R      2.2f
#define RING_THIN   0.75f
#define RING_STEM   1.6f
#define RING_ARM    0.6f
#define RING_HEAD   0.9f
#define RING_U_X    0.6f

// 逆时针（右侧通行）的环岛：整圈细环（半透明）+ 下方进口 + 沿环走过的那段粗弧 + 径向出口和箭头头，
// 粗弧和细环同圆心，粗弧内外沿把细环包住。顺时针的画完左右镜像。
// exit：出口相对进环方向的转角，负左正右，±180 掉头；UK_RING_EXIT_ANY = 不知道哪个出口。
static void ring_path(arrow_t *a, int exit, float w)
{
    float rho = RING_R * w, half = w / 2;
    uk_arrow_style_t keep = a->style;
    // 箭头头按环岛比例缩一点；表盘自己的特大头（宽过 3 杆宽）在环岛上会压住细环和进口，封顶
    a->style.head_width = fminf(a->style.head_width, 3.0f) * RING_HEAD;
    a->style.head_length = fminf(a->style.head_length, 2.2f) * RING_HEAD;
    float ov = head_overlap(&a->style) * w;
    arrow_arc(a, (arrow_point_t){0, 0}, rho, RING_THIN * w, 0, 360, a->c);
    if (a->n > 0) a->prim[a->n - 1].faint = true;
    float bottom = snap_e(a, rho + half + RING_STEM * w);
    if (exit != UK_RING_EXIT_ANY && (exit <= -180 || exit >= 180)) {
        // 掉头：棒棒糖形。进口在右、出口在左，两根竖杆平行，粗弧绕满上面一大圈
        float x = snap_c(a, RING_U_X * rho), y = sqrtf(rho * rho - x * x);
        float at = DEG(atan2f(y, x));
        arrow_point_t base = {-x, snap_e(a, rho + half + 0.3f * w)};
        float tip = base.y + a->style.head_length * w;
        bottom = fmaxf(bottom, snap_e(a, tip));
        stroke(a, (arrow_point_t){x, bottom}, (arrow_point_t){x, y}, w, a->c);
        p_disc(a, x, y, half, a->c);
        arrow_arc(a, (arrow_point_t){0, 0}, rho, w, 180 - at, 360 + at, a->c);
        p_disc(a, -x, y, half, a->c);
        stroke(a, (arrow_point_t){-x, y}, along(base, (arrow_point_t){0, 1}, ov), w, a->c);
        arrow_head(a, base, (arrow_point_t){0, 1}, w, a->c);
        if (a->style.round_cap) p_disc(a, x, bottom, half, a->c);
        a->style = keep;
        return;
    }
    // 进口：从正下方进，杆顶停在环的内沿：接口两侧的细环被整根杆盖住，又不伸进中间的空洞
    stroke(a, (arrow_point_t){0, bottom}, (arrow_point_t){0, rho - half}, w, a->c);
    if (a->style.round_cap) p_disc(a, 0, bottom, half, a->c);
    if (exit == UK_RING_EXIT_ANY) {
        // 不知道出口：沿环逆时针绕半圈到顶上，箭头头顺着环往左
        arrow_arc(a, (arrow_point_t){0, 0}, rho, w, 270, 450, a->c);
        // 弧顶接一小段切向直杆伸进箭头头（开口 V 形要伸到叉臂交点），和其他出口一样
        arrow_point_t d = {-1, 0}, base = snap_base(a, (arrow_point_t){0, -rho}, d);
        stroke(a, (arrow_point_t){0.1f * w, -rho}, along(base, d, ov), w, a->c);
        arrow_head(a, base, d, w, a->c);
    } else {
        float sweep = fminf(300, fmaxf(60, 180 - exit));
        float te = 90 - sweep;           // 出口在圆上的角度（LVGL 角度：0 = 3 点，顺时针增加）
        float a0 = te;
        while (a0 < 0) a0 += 360;
        arrow_arc(a, (arrow_point_t){0, 0}, rho, w, a0, a0 + sweep, a->c);
        arrow_point_t u = {cosf(RAD(te)), sinf(RAD(te))};
        arrow_point_t base = snap_base(a, along((arrow_point_t){0, 0}, u, rho + half + RING_ARM * w), u);
        stroke(a, along((arrow_point_t){0, 0}, u, rho - half), along(base, u, ov), w, a->c);
        arrow_head(a, base, u, w, a->c);
    }
    a->style = keep;
}

static void mirror_x(arrow_t *a)
{
    for (int i = 0; i < a->n; i++) {
        prim_t *p = &a->prim[i];
        p->p[0] = -p->p[0];
        if (p->t == ARROW_LINE || p->t == ARROW_TRI) p->p[2] = -p->p[2];
        if (p->t == ARROW_TRI) p->p[4] = -p->p[4];
        if (p->t == ARROW_ARC) {
            float a0 = 180 - p->p[4], a1 = 180 - p->p[3];
            while (a0 < 0) { a0 += 360; a1 += 360; }
            p->p[3] = a0;
            p->p[4] = a1;
        }
    }
}

static void shape_build(arrow_t *a)
{
    a->n = 0;
    a->ver++;
    const uk_arrow_style_t *s = &a->style;
    float deg = fminf(150, fmaxf(-150, a->deg));
    float w = 24 * a->line_k;
    switch (a->kind) {
    case UK_ARW_TURN:
    case UK_ARW_PREVIEW: {
        bool preview = a->kind == UK_ARW_PREVIEW;
        float root = s->root && (fabsf(deg) >= 1 || preview) ? turn_len(TURN_ROOT, deg) * w * s->root_k : 0;
        float arm = turn_len(TURN_ARM, deg) * w * (fabsf(deg) < 1 ? 1 : s->arm_k);
        if (preview) {
            root *= s->preview_root;
            arm *= s->preview_arm;
        }
        // 往回拐（> 90°）时箭头头靠近根部：末段至少长到头底边靠根部的那个角离根部杆边还有 0.3 倍杆宽
        if (root > 0 && fabsf(deg) > 90)
            arm = fmaxf(arm, (0.8f * w + fabsf(cosf(RAD(deg))) * head_half(s, w)) / sinf(RAD(fabsf(deg))));
        turn_path(a, deg, w, root, arm, preview ? a->c2 : a->c);
        break;
    }
    case UK_ARW_UTURN: {
        float side = a->deg > 0 ? -1 : 1;
        float r = snap_c(a, w * u_radius(s, w));
        float root = s->root ? snap_e(a, w * s->u_root * s->root_k) : 0;
        float join = 0.1f * w;
        if (root > 0) stroke(a, (arrow_point_t){side * r, root}, (arrow_point_t){side * r, -join}, w, a->c);
        if (s->round_cap && root > 0) p_disc(a, side * r, root, w / 2, a->c);
        arrow_arc(a, (arrow_point_t){0, 0}, r, w, 180, 360, a->c);
        p_disc(a, r, 0, w / 2, a->c);    // 两腿和圆顶的接线垫实，同转向的圆弧
        p_disc(a, -r, 0, w / 2, a->c);
        arrow_point_t base = {-side * r, snap_e(a, w * s->u_exit)};
        stroke(a, (arrow_point_t){base.x, -join},
               along(base, (arrow_point_t){0, 1}, head_overlap(s) * w), w, a->c);
        arrow_head(a, base, (arrow_point_t){0, 1}, w, a->c);
        break;
    }
    case UK_ARW_ARRIVE: {
        prim_t *p = p_add(a, ARROW_RING, a->c);
        if (p) { p->p[2] = s->arrive_ring; p->w = 88; }
        if (s->arrive_dot > 0) p_disc(a, 0, 0, 88 * s->arrive_dot, a->c);
        break;
    }
    case UK_ARW_RING:
    case UK_ARW_RING_CW: {
        bool cw = a->kind == UK_ARW_RING_CW;
        int exit = a->deg == UK_RING_EXIT_ANY ? a->deg : cw ? -a->deg : a->deg;
        ring_path(a, exit, w);
        if (cw) mirror_x(a);
        break;
    }
    default:
        break;
    }
}

static void arc_bounds(const prim_t *p, float *x0, float *y0, float *x1, float *y1)
{
    const float *q = p->p;
    float radii[] = {fmaxf(0, q[2] - p->w / 2), q[2] + p->w / 2};
    for (int i = 0; i < 2; ++i) {
        float angles[] = {q[3], q[4], 0, 90, 180, 270, 360, 450, 540, 630, 720};
        for (int j = 0; j < 11; ++j) {
            if (angles[j] < q[3] || angles[j] > q[4]) continue;
            float x = q[0] + radii[i] * cosf(RAD(angles[j]));
            float y = q[1] + radii[i] * sinf(RAD(angles[j]));
            *x0 = fminf(*x0, x); *x1 = fmaxf(*x1, x);
            *y0 = fminf(*y0, y); *y1 = fmaxf(*y1, y);
        }
    }
}

// 一个图元的外框（局部坐标）
static void prim_bounds(const prim_t *p, float *x0, float *y0, float *x1, float *y1)
{
    if (p->t == ARROW_ARC) {
        arc_bounds(p, x0, y0, x1, y1);
    } else {
        int pts = p->t == ARROW_TRI ? 3 : p->t == ARROW_LINE ? 2 : 1;
        float px = p->t >= ARROW_DISC ? p->w : 0, py = px;
        if (p->t == ARROW_LINE) {
            float dx = p->p[2] - p->p[0], dy = p->p[3] - p->p[1];
            float half = p->w / (2 * hypotf(dx, dy));
            px = fabsf(dy) * half;
            py = fabsf(dx) * half;
        }
        for (int j = 0; j < pts; j++) {
            *x0 = fminf(*x0, p->p[2 * j] - px); *x1 = fmaxf(*x1, p->p[2 * j] + px);
            *y0 = fminf(*y0, p->p[2 * j + 1] - py); *y1 = fmaxf(*y1, p->p[2 * j + 1] + py);
        }
    }
}

static void shape_bounds(const arrow_t *a, float *x0, float *y0, float *x1, float *y1)
{
    *x0 = 1e9f; *y0 = 1e9f; *x1 = -1e9f; *y1 = -1e9f;
    for (int i = 0; i < a->n; i++) prim_bounds(&a->prim[i], x0, y0, x1, y1);
}

static void arrow_build(arrow_t *a)
{
    a->snap_s = 0;
    shape_build(a);
    a->env_w = a->env_h = 0;
    if (a->style.fit_each) return;
    // 统一缩放：量出这个样式下直行、左右 45/90/135°、左右掉头的外框，取最大宽和最大高
    static const struct { uk_arw_t kind; int deg; } set[] = {
        {UK_ARW_TURN, 0}, {UK_ARW_TURN, -45}, {UK_ARW_TURN, 45}, {UK_ARW_TURN, -90}, {UK_ARW_TURN, 90},
        {UK_ARW_TURN, -135}, {UK_ARW_TURN, 135}, {UK_ARW_UTURN, 0}, {UK_ARW_UTURN, 1},
        // 环岛另加一组：各出口一样大小，不知道出口的那种不会因为外框小就画得更大
        {UK_ARW_RING, UK_RING_EXIT_ANY}, {UK_ARW_RING, -180}, {UK_ARW_RING, -135}, {UK_ARW_RING, -90}, {UK_ARW_RING, -45},
        {UK_ARW_RING, 0}, {UK_ARW_RING, 45}, {UK_ARW_RING, 90}, {UK_ARW_RING, 135}, {UK_ARW_RING, 180},
    };
    bool ring = a->kind == UK_ARW_RING || a->kind == UK_ARW_RING_CW;
    static arrow_t t;
    for (size_t i = 0; i < sizeof set / sizeof set[0]; i++) {
        if ((set[i].kind == UK_ARW_RING) != ring) continue;
        t = *a;
        t.kind = set[i].kind == UK_ARW_RING ? a->kind : set[i].kind;
        t.deg = set[i].deg;
        shape_build(&t);
        float x0, y0, x1, y1;
        shape_bounds(&t, &x0, &y0, &x1, &y1);
        a->env_w = fmaxf(a->env_w, x1 - x0);
        a->env_h = fmaxf(a->env_h, y1 - y0);
    }
}

// ---- 有向距离场：点 (x, y) 到图元边界的距离（像素），里面为负 ----

static float sd_seg_box(float x, float y, float ax, float ay, float bx, float by, float h)
{
    float dx = bx - ax, dy = by - ay, l = hypotf(dx, dy);
    if (l < 1e-6f) return hypotf(x - ax, y - ay) - h;
    dx /= l; dy /= l;
    float px = x - ax, py = y - ay;
    float t = px * dx + py * dy, n = fabsf(-px * dy + py * dx);
    float qx = fabsf(t - l / 2) - l / 2, qy = n - h;
    float ox = fmaxf(qx, 0), oy = fmaxf(qy, 0);
    return hypotf(ox, oy) + fminf(fmaxf(qx, qy), 0);
}

static float sd_tri(float x, float y, const float *v)
{
    float e0x = v[2] - v[0], e0y = v[3] - v[1], e1x = v[4] - v[2], e1y = v[5] - v[3], e2x = v[0] - v[4], e2y = v[1] - v[5];
    float v0x = x - v[0], v0y = y - v[1], v1x = x - v[2], v1y = y - v[3], v2x = x - v[4], v2y = y - v[5];
    float t0 = fminf(fmaxf((v0x * e0x + v0y * e0y) / (e0x * e0x + e0y * e0y), 0), 1);
    float t1 = fminf(fmaxf((v1x * e1x + v1y * e1y) / (e1x * e1x + e1y * e1y), 0), 1);
    float t2 = fminf(fmaxf((v2x * e2x + v2y * e2y) / (e2x * e2x + e2y * e2y), 0), 1);
    float p0x = v0x - e0x * t0, p0y = v0y - e0y * t0;
    float p1x = v1x - e1x * t1, p1y = v1y - e1y * t1;
    float p2x = v2x - e2x * t2, p2y = v2y - e2y * t2;
    float s = e0x * e2y - e0y * e2x > 0 ? 1 : -1;
    float d0 = p0x * p0x + p0y * p0y, s0 = s * (v0x * e0y - v0y * e0x);
    float d1 = p1x * p1x + p1y * p1y, s1 = s * (v1x * e1y - v1y * e1x);
    float d2 = p2x * p2x + p2y * p2y, s2 = s * (v2x * e2y - v2y * e2x);
    float d = fminf(d0, fminf(d1, d2)), sg = fminf(s0, fminf(s1, s2));
    return -sqrtf(d) * (sg < 0 ? -1 : 1);
}

// 圆弧：圆心 (cx, cy)，中心线半径 R，半宽 h，LVGL 角度 a0..a1（0 = 3 点，顺时针增加），两端平头
static float sd_arc(float x, float y, float cx, float cy, float R, float h, float a0, float a1)
{
    float px = x - cx, py = y - cy;
    float dr = fabsf(hypotf(px, py) - R) - h;
    float sweep = a1 - a0;
    if (sweep >= 359.99f) return dr;
    float u0x = cosf(RAD(a0)), u0y = sinf(RAD(a0)), u1x = cosf(RAD(a1)), u1y = sinf(RAD(a1));
    float c0 = sd_seg_box(px, py, u0x * (R - h), u0y * (R - h), u0x * (R + h), u0y * (R + h), 0);
    float c1 = sd_seg_box(px, py, u1x * (R - h), u1y * (R - h), u1x * (R + h), u1y * (R + h), 0);
    float cap = fminf(c0, c1);
    float t = DEG(atan2f(py, px)) - a0;
    t -= 360 * floorf(t / 360);
    if (t <= sweep) return fmaxf(dr, -cap);
    return cap;
}

static float prim_sd(const prim_t *p, float x, float y, float ox, float oy, float s)
{
    const float *q = p->p;
    float d;
    switch (p->t) {
    case ARROW_LINE:
        d = sd_seg_box(x, y, ox + q[0] * s, oy + q[1] * s, ox + q[2] * s, oy + q[3] * s, p->w * s / 2);
        break;
    case ARROW_TRI: {
        float v[6];
        for (int j = 0; j < 3; j++) { v[2 * j] = ox + q[2 * j] * s; v[2 * j + 1] = oy + q[2 * j + 1] * s; }
        d = sd_tri(x, y, v);
        break;
    }
    case ARROW_DISC:
        d = hypotf(x - ox - q[0] * s, y - oy - q[1] * s) - p->w * s;
        break;
    case ARROW_RING: {
        float half = p->w * q[2] / 2;
        d = fabsf(hypotf(x - ox - q[0] * s, y - oy - q[1] * s) - (p->w - half) * s) - half * s;
        break;
    }
    default:
        d = sd_arc(x, y, ox + q[0] * s, oy + q[1] * s, q[2] * s, p->w * s / 2, q[3], q[4]);
        break;
    }
    return d;
}

// 图元属不属于这一组：描边组（kind 0）收所有实色图元，细环、实色组按颜色分
static bool in_group(const arrow_t *a, const prim_t *p, int kind, uint32_t c, float grow)
{
    if (kind == 0) return !p->faint;
    if ((p->faint ? 1 : 2) != kind) return false;
    return (p->faint && grow > 0 ? a->style.outline_color : p->c) == c;
}

static void masks_free(arrow_t *a)
{
    for (int i = 0; i < a->nmask; i++) lv_free(a->mask[i].buf);
    a->nmask = 0;
}

// 光栅化：每个图元只扫自己的外框，覆盖率 = clamp(0.5 - 距离, 0, 1)，同一遮罩里取最大（= 距离取最小，即并集）。
// 采样点在像素中心。镜像轴落在像素网格的对称位置上，左右转的遮罩逐像素镜像
static void masks_build(arrow_t *a, int bw, int bh, float ox, float oy, float s)
{
    masks_free(a);
    float grow = a->style.outline;
    // 分组：描边（所有图元外扩），半透明细环，然后每种颜色一组
    typedef struct { uint32_t c; lv_opa_t opa; int kind; } group_t;   // kind：0 描边，1 细环，2 实色
    group_t g[4];
    int ng = 0;
    if (grow > 0) g[ng++] = (group_t){a->style.outline_color, LV_OPA_COVER, 0};
    for (int i = 0; i < a->n && ng < 4; i++) {
        const prim_t *p = &a->prim[i];
        int kind = p->faint ? 1 : 2;
        bool found = false;
        // 有描边的样式（白杆深边）细环用描边色：白色半透明落在浅底上看不见
        uint32_t c = p->faint && grow > 0 ? a->style.outline_color : p->c;
        for (int j = 0; j < ng; j++) if (g[j].kind == kind && g[j].c == c) found = true;
        if (!found) g[ng++] = (group_t){c, p->faint ? ARROW_FAINT_OPA : LV_OPA_COVER, kind};
    }
    // 细环先画，实色在上
    for (int i = 1; i < ng; i++)
        for (int j = i; j > 0 && g[j].kind < g[j - 1].kind; j--) { group_t t = g[j]; g[j] = g[j - 1]; g[j - 1] = t; }

    for (int k = 0; k < ng; k++) {
        // 这一组的像素外框
        float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        for (int i = 0; i < a->n; i++) {
            const prim_t *p = &a->prim[i];
            if (!in_group(a, p, g[k].kind, g[k].c, grow)) continue;
            prim_bounds(p, &x0, &y0, &x1, &y1);
        }
        float e = (g[k].kind == 0 ? grow : 0) + 1;
        int ix0 = (int)floorf(ox + x0 * s - e), iy0 = (int)floorf(oy + y0 * s - e);
        int ix1 = (int)ceilf(ox + x1 * s + e), iy1 = (int)ceilf(oy + y1 * s + e);
        if (ix0 < 0) ix0 = 0;
        if (iy0 < 0) iy0 = 0;
        if (ix1 > bw) ix1 = bw;
        if (iy1 > bh) iy1 = bh;
        int mw = ix1 - ix0, mh = iy1 - iy0;
        if (mw <= 0 || mh <= 0) continue;
        uint8_t *buf = lv_malloc_zeroed((size_t)mw * mh);
        if (!buf) continue;
        for (int i = 0; i < a->n; i++) {
            const prim_t *p = &a->prim[i];
            if (!in_group(a, p, g[k].kind, g[k].c, grow)) continue;
            float gr = g[k].kind == 0 ? grow : 0;
            float px0 = 1e9f, py0 = 1e9f, px1 = -1e9f, py1 = -1e9f;
            prim_bounds(p, &px0, &py0, &px1, &py1);
            int jx0 = (int)floorf(ox + px0 * s - gr - 1) - ix0, jy0 = (int)floorf(oy + py0 * s - gr - 1) - iy0;
            int jx1 = (int)ceilf(ox + px1 * s + gr + 1) - ix0, jy1 = (int)ceilf(oy + py1 * s + gr + 1) - iy0;
            if (jx0 < 0) jx0 = 0;
            if (jy0 < 0) jy0 = 0;
            if (jx1 > mw) jx1 = mw;
            if (jy1 > mh) jy1 = mh;
            for (int y = jy0; y < jy1; y++) {
                uint8_t *row = buf + (size_t)y * mw;
                for (int x = jx0; x < jx1; x++) {
                    float d = prim_sd(p, ix0 + x + 0.5f, iy0 + y + 0.5f, ox, oy, s) - gr;
                    float cov = 0.5f - d;
                    if (cov <= 0) continue;
                    uint8_t v = cov >= 1 ? 255 : (uint8_t)lroundf(cov * 255);
                    if (v > row[x]) row[x] = v;
                }
            }
        }
        arrow_mask_t *m = &a->mask[a->nmask++];
        m->buf = buf;
        m->x = ix0; m->y = iy0;
        m->c = g[k].c; m->opa = g[k].opa;
        memset(&m->img, 0, sizeof m->img);
        m->img.header.magic = LV_IMAGE_HEADER_MAGIC;
        m->img.header.cf = LV_COLOR_FORMAT_A8;
        m->img.header.w = mw;
        m->img.header.h = mh;
        m->img.header.stride = mw;
        m->img.data = buf;
        m->img.data_size = (uint32_t)mw * mh;
    }
}

// 坐标 v 取整到格点 lat + k（k 整数）上，正好在两格中间时往 axis 那边取：关于 axis 对称的两个值取整后仍对称
static float snap_sym(float v, float lat, float axis)
{
    float t = v - lat, f = floorf(t), r = t - f;
    float lo = lat + f, hi = lo + 1;
    if (fabsf(r - 0.5f) < 1e-3f) return fabsf(lo - axis) <= fabsf(hi - axis) ? lo : hi;
    return r < 0.5f ? lo : hi;
}

static void arrow_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    arrow_t *a = lv_obj_get_user_data(o);
    if (a->n == 0) return;
    lv_layer_t *layer = lv_event_get_layer(e);

    lv_area_t box;
    lv_obj_get_coords(o, &box);
    int bw = lv_area_get_width(&box), bh = lv_area_get_height(&box);
    if (a->mask_ver != a->ver || a->mask_w != bw || a->mask_h != bh) {
        float x0, y0, x1, y1;
        if (a->snap_s > 0) {
            a->snap_s = 0;
            shape_build(a);
        }
        shape_bounds(a, &x0, &y0, &x1, &y1);
        float m = 3 + 2 * a->style.outline;   // 描边算在框里
        float s = fminf((bw - m) / (x1 - x0), (bh - m) / (y1 - y0));
        bool uni = a->env_w > 0 && a->kind != UK_ARW_ARRIVE;
        // 统一缩放：按各方向的最大外框定比例（到达靶心另算）。环岛比转向牌大，框装不下时只能缩小
        if (uni) s = fminf(s, fminf((bw - m) / a->env_w, (bh - m) / a->env_h));
        // 杆宽取整像素：杆的两边正好落在像素边上
        float lw = 24 * a->line_k * s;
        if (uni && lw >= 3) {
            s = floorf(lw + 0.01f) / (24 * a->line_k);
            lw = floorf(lw + 0.01f);
        }
        masks_free(a);
        a->mask_ver = a->ver; a->mask_w = bw; a->mask_h = bh;
        if (s <= 0) return;
        // 格点：杆宽奇数时杆中线在像素中心（半整数），偶数时在像素边（整数）。
        // 镜像轴取框中线，再落到格点上（框宽和杆宽奇偶不配时偏半像素），竖杆中线关于轴对称取整
        float lat = uni ? fmodf(lroundf(lw), 2) / 2 : 0;
        if (uni) {
            a->snap_s = s;
            a->snap_lat = lat;
            shape_build(a);
            shape_bounds(a, &x0, &y0, &x1, &y1);
            a->mask_ver = a->ver;
        }
        float axis = uni ? snap_sym(bw / 2.0f, lat, -1e9f) : bw / 2.0f;
        float ox = axis - (x0 + x1) / 2 * s;
        float oy = bh / 2.0f - (y0 + y1) / 2 * s;
        if (uni) {
            ox = snap_sym(ox, lat, axis);
            oy = snap_sym(oy, lat, -1e9f);
        }
        masks_build(a, bw, bh, ox, oy, s);
    }
    for (int i = 0; i < a->nmask; i++) {
        arrow_mask_t *m = &a->mask[i];
        lv_draw_image_dsc_t d;
        lv_draw_image_dsc_init(&d);
        d.src = &m->img;
        d.recolor = lv_color_hex(m->c);
        d.recolor_opa = LV_OPA_COVER;
        d.opa = m->opa;
        lv_area_t area = {box.x1 + m->x, box.y1 + m->y,
                          box.x1 + m->x + m->img.header.w - 1, box.y1 + m->y + m->img.header.h - 1};
        lv_draw_image(layer, &d, &area);
    }
}

static void arrow_delete(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    arrow_t *a = lv_obj_get_user_data(o);
    if (a) masks_free(a);
    free_user_data(e);
}

lv_obj_t *uk_arrow(lv_obj_t *p, int w, int h, float line_k)
{
    lv_obj_t *o = custom_obj(p, w, h, arrow_draw, sizeof(arrow_t));
    lv_obj_add_event_cb(o, arrow_delete, LV_EVENT_DELETE, NULL);
    arrow_t *a = lv_obj_get_user_data(o);
    a->line_k = line_k > 0 && isfinite(line_k) ? line_k : 1;
    a->style = uk_arrow_default_style;
    a->kind = UK_ARW_NONE;
    return o;
}

void uk_arrow_set(lv_obj_t *o, uk_arw_t kind, int deg, uint32_t c, uint32_t c2)
{
    arrow_t *a = lv_obj_get_user_data(o);
    if (a->kind == kind && a->deg == deg && a->c == c && a->c2 == c2) return;
    a->kind = kind; a->deg = deg; a->c = c; a->c2 = c2;
    arrow_build(a);
    lv_obj_invalidate(o);
}

void uk_arrow_set_style(lv_obj_t *o, const uk_arrow_style_t *style)
{
    arrow_t *a = lv_obj_get_user_data(o);
    a->style = style ? *style : uk_arrow_default_style;
    arrow_build(a);
    lv_obj_invalidate(o);
}

// ================= 数据 =================

// nav_dir：'L' 'R' 'S' 'U' 'A'，SL/SR 两个字母的方向用小写 'l' 'r' 表示。
// 转向角取整到 45° 一档（直行、45°、90°、135°），各表盘的箭头都只画这几档（D3 O1）。
uk_arw_t uk_nav_arrow(const ride_state_t *s, int *deg)
{
    char d = s->nav_dir;
    *deg = 0;
    if (d == 'A') return UK_ARW_ARRIVE;
    if (s->nav_ring == 1 || s->nav_ring == 2) {
        *deg = s->nav_ring_has_exit ? s->nav_ring_exit : UK_RING_EXIT_ANY;
        return s->nav_ring == 2 ? UK_ARW_RING_CW : UK_ARW_RING;
    }
    if (d == 'U') {
        *deg = s->nav_has_angle && s->nav_angle > 0 ? 1 : 0;   // 右掉头（S3 扩展：U 带正角度）
        return UK_ARW_UTURN;
    }
    int def = d == 'L' ? -90 : d == 'R' ? 90 : d == 'l' ? -45 : d == 'r' ? 45 : 0;
    if (def == 0) return UK_ARW_TURN;   // 直行和不认识的
    int a = def;
    if (s->nav_has_angle && ((def < 0 && s->nav_angle < 0) || (def > 0 && s->nav_angle > 0))) a = s->nav_angle;
    int step = (abs(a) + 22) / 45;
    if (step < 1) step = 1;
    if (step > 3) step = 3;
    *deg = a < 0 ? -45 * step : 45 * step;
    return UK_ARW_TURN;
}

const char *uk_nav_action(const ride_state_t *s)
{
    if (s->nav_dir != 'A' && (s->nav_ring == 1 || s->nav_ring == 2)) {
        if (!s->nav_ring_has_exit) return "进入环岛";
        int e = s->nav_ring_exit;
        if (e >= 150 || e <= -150) return "环岛掉头";
        if (e > 30) return "环岛右转";
        if (e < -30) return "环岛左转";
        return "环岛直行";
    }
    switch (s->nav_dir) {
    case 'L': return "左转";
    case 'R': return "右转";
    case 'l': return "靠左行驶";
    case 'r': return "靠右行驶";
    case 'U': return s->nav_has_angle && s->nav_angle > 0 ? "右掉头" : "掉头";
    case 'A': return "到达目的地";
    default: return "直行";
    }
}

void uk_dist(int m, char *num, int n, const char **unit)
{
    if (m < 0) m = 0;
    if (m >= 1000) {
        snprintf(num, n, "%d.%d", m / 1000, (m % 1000) / 100);
        *unit = "km";
    } else {
        snprintf(num, n, "%d", m);
        *unit = "m";
    }
}

bool uk_speed_ok(const ride_state_t *s)
{
    return s->speed_src != SPD_NONE;
}

bool uk_gps_ok(const ride_state_t *s)
{
    return s->gps_ms > 0 && uk_now_ms - s->gps_ms <= 5000;
}

int uk_speed(const ride_state_t *s)
{
    return (int)lroundf(s->speed_kmh);
}

int64_t uk_now_ms;

bool uk_nav_stale(const ride_state_t *s)
{
    return s->phone_connected && s->nav_active && uk_now_ms - s->phone_msg_ms > UK_STALE_MS;
}

// ================= 底图和遮盖弧 =================

lv_obj_t *uk_bgimg(lv_obj_t *p, const void *src)
{
    lv_obj_t *img = lv_image_create(p);
    lv_image_set_src(img, src);
    lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(img, LV_ALIGN_TOP_LEFT, 0, 0);
    return img;
}

lv_obj_t *uk_cover(lv_obj_t *p, int r, int w, int start, int sweep, uint32_t c)
{
    // 比底图上的环外扩 1 像素、加宽 2 像素，盖住环的抗锯齿边
    lv_obj_t *a = uk_arc(p, r + 1, w + 2, start, sweep, 0, c);
    lv_arc_set_mode(a, LV_ARC_MODE_REVERSE);
    lv_arc_set_value(a, 1000);
    return a;
}

void uk_cover_set(lv_obj_t *a, int permille)
{
    if (permille < 0) permille = 0;
    if (permille > 1000) permille = 1000;
    if (lv_arc_get_value(a) != 1000 - permille) lv_arc_set_value(a, 1000 - permille);
}

int64_t uk_anim_until;

void uk_anim_for(int ms)
{
    if (uk_anim_until < uk_now_ms + ms) uk_anim_until = uk_now_ms + ms;
}

// ================= 文字图片 =================

#define TEXT_R 200   // 文字必须在这个半径以内

typedef struct {
    int slot, y, seq;
    lv_image_dsc_t dsc;
} timg_t;

static void timg_free(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    timg_t *t = lv_obj_get_user_data(o);
    if (!t) return;
    lv_free((void *)t->dsc.data);
    lv_free(t);
    lv_obj_set_user_data(o, NULL);
}

lv_obj_t *uk_timg(lv_obj_t *p, int slot, int y, uint8_t tint)
{
    lv_obj_t *img = lv_image_create(p);
    lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
    // A8：每像素一个透明度，颜色用 recolor（白），亮度用整体透明度
    lv_obj_set_style_image_recolor(img, lv_color_white(), 0);
    lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
    lv_obj_set_style_image_opa(img, tint, 0);
    timg_t *t = lv_malloc_zeroed(sizeof(timg_t));
    t->slot = slot;
    t->y = y;
    t->seq = -1;
    lv_obj_set_user_data(img, t);
    lv_obj_add_event_cb(img, timg_free, LV_EVENT_DELETE, NULL);
    lv_obj_add_flag(img, LV_OBJ_FLAG_HIDDEN);
    return img;
}

// 图的四个角都要落在半径 TEXT_R 的圆里，不行就等比缩小（最多到一半）
static void timg_place(lv_obj_t *o, timg_t *t)
{
    int w = t->dsc.header.w, h = t->dsc.header.h;
    if (!w) return;
    float s = 1;
    for (int it = 0; it < 4; it++) {
        float dy = fmaxf(fabsf((float)(t->y - UK_C)), fabsf(t->y + h * s - UK_C));
        float half = dy < TEXT_R ? sqrtf((float)TEXT_R * TEXT_R - dy * dy) : 0;
        if (w * s / 2 <= half) break;
        s = 2 * half / w;
    }
    if (s < 0.5f) s = 0.5f;
    lv_obj_set_size(o, w, h);
    lv_image_set_pivot(o, w / 2, 0);
    lv_image_set_scale(o, (uint32_t)lroundf(s * 256));
    lv_obj_set_pos(o, UK_C - w / 2, t->y);
}

bool uk_timg_update(lv_obj_t *o, const ride_state_t *s)
{
    timg_t *t = lv_obj_get_user_data(o);
    if (t->seq != s->img_seq[t->slot]) {
        t->seq = s->img_seq[t->slot];
        uint8_t *nib = lv_malloc(MN_IMG_MAX);
        uint16_t w;
        uint8_t h;
        lv_free((void *)t->dsc.data);
        memset(&t->dsc, 0, sizeof t->dsc);
        if (nib && ride_img_get(t->slot, nib, &w, &h)) {
            uint8_t *a8 = lv_malloc((size_t)w * h);
            if (a8) {
                for (int y = 0; y < h; y++)
                    for (int x = 0; x < w; x++) a8[y * w + x] = motonav_img_px(nib, w, x, y) * 17;
                t->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
                t->dsc.header.cf = LV_COLOR_FORMAT_A8;
                t->dsc.header.w = w;
                t->dsc.header.h = h;
                t->dsc.header.stride = w;
                t->dsc.data = a8;
                t->dsc.data_size = (uint32_t)w * h;
            }
        }
        lv_free(nib);
        lv_image_set_src(o, NULL);
        if (t->dsc.data) {
            lv_image_set_src(o, &t->dsc);
            timg_place(o, t);
        }
    }
    uk_show(o, t->dsc.data != NULL);
    return t->dsc.data != NULL;
}

void uk_timg_move(lv_obj_t *o, int y)
{
    timg_t *t = lv_obj_get_user_data(o);
    if (t->y == y) return;
    t->y = y;
    timg_place(o, t);
}

// ================= 车道 =================

#define C_LANE_SEP 0x333333
#define C_LANE_DIM 0x6B6B6B

typedef struct {
    mn_lanes_t l;
    int max_w, h;
} lanes_t;

// 高德车道方向码 → 方向位：1 直行 2 左转 4 右转 8 左掉头 16 右掉头
static uint8_t lane_flags(uint8_t code)
{
    static const uint8_t t[13] = {1, 2, 1 | 2, 4, 1 | 4, 8, 2 | 4, 1 | 2 | 4, 16, 1 | 8, 1 | 16, 2 | 8, 4 | 16};
    return code < 13 ? t[code] : 1;
}

static void tri(lv_layer_t *layer, float x1, float y1, float x2, float y2, float x3, float y3, uint32_t c)
{
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.p[0].x = (int32_t)lroundf(x1); d.p[0].y = (int32_t)lroundf(y1);
    d.p[1].x = (int32_t)lroundf(x2); d.p[1].y = (int32_t)lroundf(y2);
    d.p[2].x = (int32_t)lroundf(x3); d.p[2].y = (int32_t)lroundf(y3);
    d.color = lv_color_hex(c);
    lv_draw_triangle(layer, &d);
}

// 箭头头部：底边中点 (x, y)，尖朝 deg（0 向上，顺时针）
static void lane_head(lv_layer_t *L, float x, float y, float deg, float s, uint32_t c)
{
    float a = RAD(deg), dx = sinf(a), dy = -cosf(a), px = cosf(a), py = sinf(a);
    tri(L, x + dx * s, y + dy * s, x + px * s * 0.8f, y + py * s * 0.8f, x - px * s * 0.8f, y - py * s * 0.8f, c);
}

// 圆弧折线；角度 0 朝右、90 朝下
static void lane_arc(lv_layer_t *L, float ox, float oy, float r, float a0, float a1, float w, uint32_t c)
{
    float px = ox + r * cosf(RAD(a0)), py = oy + r * sinf(RAD(a0));
    for (int i = 1; i <= 4; i++) {
        float a = RAD(a0 + (a1 - a0) * i / 4);
        float nx = ox + r * cosf(a), ny = oy + r * sinf(a);
        line(L, px, py, nx, ny, w, c, true);
        px = nx; py = ny;
    }
}

// 一条车道里的方向符号；cx 车道中心，y0 顶，h 高
static void lane_glyph(lv_layer_t *L, float cx, float y0, float h, uint8_t f, uint32_t c)
{
    float k = h / 32.0f, w = 4.6f * k, hs = 6.8f * k, base = y0 + h, top = y0 + 3 * k;
    if (!(f & 31)) f = 1;
    if (f & 1) {
        line(L, cx, base, cx, top + hs, w, c, true);
        lane_head(L, cx, top + hs, 0, hs, c);
    }
    if (f & (2 | 4)) {
        float rr = 4.5f * k, arm = 9.0f * k, cy = y0 + h * ((f & 1) ? 0.6f : 0.42f);
        line(L, cx, base, cx, cy + rr, w, c, true);
        if (f & 4) {
            lane_arc(L, cx + rr, cy + rr, rr, 180, 270, w, c);
            line(L, cx + rr, cy, cx + arm, cy, w, c, true);
            lane_head(L, cx + arm, cy, 90, hs, c);
        }
        if (f & 2) {
            lane_arc(L, cx - rr, cy + rr, rr, 0, -90, w, c);
            line(L, cx - rr, cy, cx - arm, cy, w, c, true);
            lane_head(L, cx - arm, cy, -90, hs, c);
        }
    }
    if (f & (8 | 16)) {
        float u = 4.2f * k, ut = top + 6 * k + u, down = y0 + h * 0.62f;
        line(L, cx, base, cx, ut, w, c, true);
        if (f & 8) {
            lane_arc(L, cx - u, ut, u, 0, -180, w, c);
            line(L, cx - 2 * u, ut, cx - 2 * u, down - hs, w, c, true);
            lane_head(L, cx - 2 * u, down - hs, 180, hs, c);
        }
        if (f & 16) {
            lane_arc(L, cx + u, ut, u, 180, 360, w, c);
            line(L, cx + 2 * u, ut, cx + 2 * u, down - hs, w, c, true);
            lane_head(L, cx + 2 * u, down - hs, 180, hs, c);
        }
    }
}

static void lanes_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lanes_t *t = lv_obj_get_user_data(o);
    if (!t->l.n) return;
    lv_layer_t *L = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    float h = t->h, lw = fminf(36 * h / 32, (float)t->max_w / t->l.n);
    float cx0 = (a.x1 + a.x2 + 1) / 2.0f, x0 = cx0 - lw * t->l.n / 2, y0 = a.y1;
    for (int i = 0; i < t->l.n; i++) {
        float cx = x0 + lw * (i + 0.5f);
        bool rec = t->l.fr[i] != 0xF;
        lane_glyph(L, cx, y0, h, lane_flags(t->l.bg[i]), rec ? C_LANE_SEP : C_LANE_DIM);
        if (rec) lane_glyph(L, cx, y0, h, lane_flags(t->l.fr[i]), 0xFFFFFF);
    }
    for (int i = 1; i < t->l.n; i++)
        for (float y = y0; y < y0 + h; y += 8) line(L, x0 + lw * i, y, x0 + lw * i, y + 4, 1, C_LANE_SEP, false);
}

lv_obj_t *uk_lanes(lv_obj_t *p, int max_w, int h, int y)
{
    lv_obj_t *o = custom_obj(p, max_w + 8, h + 6, lanes_draw, sizeof(lanes_t));
    lv_obj_add_event_cb(o, free_user_data, LV_EVENT_DELETE, NULL);
    lanes_t *t = lv_obj_get_user_data(o);
    t->max_w = max_w;
    t->h = h;
    lv_obj_align(o, LV_ALIGN_TOP_MID, 0, y);
    return o;
}

void uk_lanes_set(lv_obj_t *o, const mn_lanes_t *l)
{
    lanes_t *t = lv_obj_get_user_data(o);
    uk_show(o, l->n > 0);
    if (memcmp(&t->l, l, sizeof *l) == 0) return;
    t->l = *l;
    lv_obj_invalidate(o);
}

// ================= 限速牌 =================

#define C_SIGNRED 0xE02020

lv_obj_t *uk_limit(lv_obj_t *p, int x, int y)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, 100, 90);
    lv_obj_set_pos(o, x - 50, y - 28);
    uk_dot(o, 28, C_SIGNRED, LV_ALIGN_TOP_MID, 0, 0);
    uk_dot(o, 21, 0xFFFFFF, LV_ALIGN_TOP_MID, 0, 7);
    uk_label(o, &font_px_24, 0x000000, LV_ALIGN_TOP_MID, 0, 16);   // 限速
    uk_label(o, &font_px_16, UK_GREY, LV_ALIGN_TOP_MID, 0, 62);    // 距离
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    return o;
}

void uk_limit_set(lv_obj_t *o, const ride_state_t *s, bool over)
{
    uk_show(o, s->cam_limit > 0);
    if (s->cam_limit <= 0) return;
    lv_obj_t *lim = lv_obj_get_child(o, 2), *dist = lv_obj_get_child(o, 3);
    // 三位数用小一号
    const lv_font_t *f = s->cam_limit >= 100 ? &font_px_16 : &font_px_24;
    if (lv_obj_get_style_text_font(lim, 0) != f) lv_obj_set_style_text_font(lim, f, 0);
    lv_obj_align(lim, LV_ALIGN_TOP_MID, 0, s->cam_limit >= 100 ? 20 : 16);
    uk_text(lim, "%d", s->cam_limit);
    char num[12];
    const char *unit;
    uk_dist(s->cam_limit_dist_m, num, sizeof num, &unit);
    uk_text(dist, "%s%s", num, unit);
    uk_color(dist, over ? 0xFF8080 : UK_GREY);
}

bool uk_over_speed(const ride_state_t *s)
{
    return s->cam_limit > 0 && uk_speed_ok(s) && uk_speed(s) > s->cam_limit;
}

// ================= 行程进度环 =================

#define C_TRIP_DONE 0x5A5D5A
#define C_TRIP_LEFT 0x22DD44

typedef struct {
    int r, w, pm, n;
    struct { int16_t p0, p1; uint32_t c; } seg[MN_TRAF_MAX];
} tring_t;

static void tring_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    tring_t *t = lv_obj_get_user_data(o);
    if (t->pm < 0) return;
    lv_layer_t *L = lv_event_get_layer(e);
    float cx, cy;
    center_of(o, &cx, &cy);
    int ro = t->r + t->w / 2;
    // 0 在 12 点钟（LVGL 的 270°），顺时针
#define PM_DEG(pm) (270 + (pm) * 360 / 1000)
    arc(L, cx, cy, ro, t->w, 0, 360, C_TRIP_LEFT);
    for (int i = 0; i < t->n; i++) arc(L, cx, cy, ro, t->w, PM_DEG(t->seg[i].p0) % 360, PM_DEG(t->seg[i].p1) % 360, t->seg[i].c);
    if (t->pm > 2) arc(L, cx, cy, ro, t->w, 270, PM_DEG(t->pm) % 360 == 270 ? 269 : PM_DEG(t->pm) % 360, C_TRIP_DONE);
    if (t->pm > 2 && t->pm < 998) {  // 当前位置白点
        float a = RAD(PM_DEG(t->pm));
        float x = cx + t->r * cosf(a), y = cy + t->r * sinf(a);
        arc(L, x, y, 5, 5, 0, 360, 0x000000);
        arc(L, x, y, 4, 4, 0, 360, 0xFFFFFF);
    }
#undef PM_DEG
}

lv_obj_t *uk_trip_ring(lv_obj_t *p, int r, int w)
{
    lv_obj_t *o = custom_obj(p, 2 * r + 2 * w + 8, 2 * r + 2 * w + 8, tring_draw, sizeof(tring_t));
    lv_obj_add_event_cb(o, free_user_data, LV_EVENT_DELETE, NULL);
    tring_t *t = lv_obj_get_user_data(o);
    t->r = r;
    t->w = w;
    t->pm = -1;
    return o;
}

int uk_trip_permille(const ride_state_t *s)
{
    if (!s->prog_on || !s->trip_on) return -1;
    return motonav_prog_permille(&s->prog);
}

void uk_trip_ring_set(lv_obj_t *o, const ride_state_t *s)
{
    tring_t *t = lv_obj_get_user_data(o), n = *t;
    n.pm = uk_trip_permille(s);
    n.n = 0;
    for (int i = 0; n.pm >= 0 && i < s->traf.n; i++) {
        int a, b;
        if (!motonav_traf_span(&s->prog, s->traf.seg[i].a, s->traf.seg[i].b, &a, &b)) continue;
        // 缓行黄、拥堵红、严重拥堵深红
        uint8_t st = s->traf.seg[i].st;
        n.seg[n.n].p0 = a;
        n.seg[n.n].p1 = b;
        n.seg[n.n].c = st >= 4 ? 0x900000 : st == 3 ? 0xE81C20 : 0xFFB400;
        n.n++;
    }
    uk_show(o, n.pm >= 0);
    if (memcmp(t, &n, sizeof n) == 0) return;
    *t = n;
    lv_obj_invalidate(o);
}

// ================= 红绿灯、电子眼图标 =================

static void light_box(lv_layer_t *L, float cx, float cy, float h, int y1, int y2)
{
    float w = h * 0.46f, r = h * 0.13f;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(0x202020);
    d.radius = (int)(w / 3);
    lv_area_t box = {(int)(cx - w / 2), y1, (int)(cx + w / 2), y2};
    lv_draw_rect(L, &d, &box);
    arc(L, cx, cy - h * 0.29f, (int)lroundf(r), (int)lroundf(r), 0, 360, 0xFF1414);
    arc(L, cx, cy, (int)lroundf(r), (int)lroundf(r), 0, 360, 0xFFB400);
    arc(L, cx, cy + h * 0.29f, (int)lroundf(r), (int)lroundf(r), 0, 360, 0x38E048);
}

static void light_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_layer_t *L = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    float cx, cy;
    center_of(o, &cx, &cy);
    light_box(L, cx, cy, lv_area_get_height(&a), a.y1, a.y2);
}

void uk_light_paint(lv_layer_t *L, float cx, float cy, float h)
{
    light_box(L, cx, cy, h, (int)lroundf(cy - h / 2), (int)lroundf(cy + h / 2) - 1);
}

lv_obj_t *uk_light_icon(lv_obj_t *p, int h, int x, int y)
{
    lv_obj_t *o = custom_obj(p, h, h, light_draw, 1);
    lv_obj_add_event_cb(o, free_user_data, LV_EVENT_DELETE, NULL);
    lv_obj_align(o, LV_ALIGN_TOP_LEFT, x - h / 2, y - h / 2);
    return o;
}

typedef struct {
    int icon, limit;
} camicon_t;

LV_FONT_DECLARE(font_lbl_msb_14);

// 道路安全提示（#c 图标 16–25，G1）：黄三角里画一个黑色小图形。全是线和面，自己画的，没用任何素材
static void warn_glyph(lv_layer_t *L, float cx, float cy, float h, int icon)
{
    float u = h, gx = cx, gy = cy + h * 0.1f, w = h * 0.09f > 1.5f ? h * 0.09f : 1.5f;
    const uint32_t K = 0x000000;
    switch (icon) {
    case 16:   // 急弯：竖线拐向右上，带箭头
        line(L, gx - 0.08f * u, gy + 0.24f * u, gx - 0.08f * u, gy + 0.02f * u, w, K, true);
        line(L, gx - 0.08f * u, gy + 0.02f * u, gx + 0.06f * u, gy - 0.12f * u, w, K, true);
        tri(L, gx + 0.15f * u, gy - 0.21f * u, gx + 0.01f * u, gy - 0.17f * u, gx + 0.11f * u, gy - 0.07f * u, K);
        break;
    case 17:   // 学校：一大一小两个人
        arc(L, gx - 0.09f * u, gy - 0.13f * u, (int)(0.055f * u) + 1, (int)(0.055f * u) + 1, 0, 360, K);
        line(L, gx - 0.09f * u, gy - 0.05f * u, gx - 0.09f * u, gy + 0.1f * u, w, K, true);
        line(L, gx - 0.09f * u, gy + 0.1f * u, gx - 0.15f * u, gy + 0.24f * u, w * 0.8f, K, true);
        line(L, gx - 0.09f * u, gy + 0.1f * u, gx - 0.03f * u, gy + 0.24f * u, w * 0.8f, K, true);
        arc(L, gx + 0.1f * u, gy - 0.04f * u, (int)(0.045f * u) + 1, (int)(0.045f * u) + 1, 0, 360, K);
        line(L, gx + 0.1f * u, gy + 0.02f * u, gx + 0.1f * u, gy + 0.13f * u, w, K, true);
        line(L, gx + 0.1f * u, gy + 0.13f * u, gx + 0.05f * u, gy + 0.24f * u, w * 0.8f, K, true);
        line(L, gx + 0.1f * u, gy + 0.13f * u, gx + 0.15f * u, gy + 0.24f * u, w * 0.8f, K, true);
        break;
    case 18:   // 事故多发：折线火花
        line(L, gx - 0.16f * u, gy + 0.2f * u, gx - 0.02f * u, gy - 0.02f * u, w, K, true);
        line(L, gx - 0.02f * u, gy - 0.02f * u, gx + 0.04f * u, gy + 0.08f * u, w, K, true);
        line(L, gx + 0.04f * u, gy + 0.08f * u, gx + 0.16f * u, gy - 0.16f * u, w, K, true);
        break;
    case 19:   // 人行横道：走路的人，脚下三道斑马线
        arc(L, gx + 0.02f * u, gy - 0.15f * u, (int)(0.05f * u) + 1, (int)(0.05f * u) + 1, 0, 360, K);
        line(L, gx + 0.01f * u, gy - 0.08f * u, gx - 0.02f * u, gy + 0.06f * u, w, K, true);
        line(L, gx - 0.02f * u, gy + 0.06f * u, gx - 0.1f * u, gy + 0.15f * u, w * 0.8f, K, true);
        line(L, gx - 0.02f * u, gy + 0.06f * u, gx + 0.08f * u, gy + 0.15f * u, w * 0.8f, K, true);
        for (int i = -1; i <= 1; i++)
            line(L, gx + i * 0.11f * u - 0.04f * u, gy + 0.24f * u, gx + i * 0.11f * u + 0.04f * u, gy + 0.24f * u, w * 0.8f, K, false);
        break;
    case 20:   // 陡坡：直角三角形坡面
        tri(L, gx - 0.24f * u, gy + 0.24f * u, gx + 0.22f * u, gy + 0.24f * u, gx + 0.22f * u, gy - 0.08f * u, K);
        break;
    case 21: { // 村庄：房子
        tri(L, gx, gy - 0.18f * u, gx - 0.2f * u, gy, gx + 0.2f * u, gy, K);
        lv_draw_rect_dsc_t d;
        lv_draw_rect_dsc_init(&d);
        d.bg_color = lv_color_hex(K);
        lv_area_t b = {(int)lroundf(gx - 0.14f * u), (int)lroundf(gy), (int)lroundf(gx + 0.14f * u), (int)lroundf(gy + 0.23f * u)};
        lv_draw_rect(L, &d, &b);
        break;
    }
    case 22:   // 窄桥：桥面加一道拱
        line(L, gx - 0.24f * u, gy + 0.04f * u, gx + 0.24f * u, gy + 0.04f * u, w, K, false);
        arc(L, gx, gy + 0.24f * u, (int)(0.16f * u), (int)w, 180, 360, K);
        break;
    case 23:   // 落石：左边坡，右边三块石头
        tri(L, gx - 0.24f * u, gy + 0.24f * u, gx - 0.24f * u, gy - 0.1f * u, gx - 0.02f * u, gy + 0.24f * u, K);
        arc(L, gx + 0.06f * u, gy - 0.08f * u, (int)(0.04f * u) + 1, (int)(0.04f * u) + 1, 0, 360, K);
        arc(L, gx + 0.13f * u, gy + 0.05f * u, (int)(0.045f * u) + 1, (int)(0.045f * u) + 1, 0, 360, K);
        arc(L, gx + 0.08f * u, gy + 0.18f * u, (int)(0.05f * u) + 1, (int)(0.05f * u) + 1, 0, 360, K);
        break;
    case 24:   // 隧道：半圆洞口
        arc(L, gx, gy + 0.22f * u, (int)(0.2f * u), (int)(w * 1.3f), 180, 360, K);
        line(L, gx - 0.26f * u, gy + 0.24f * u, gx + 0.26f * u, gy + 0.24f * u, w, K, false);
        break;
    default:   // 18 以外的其他提示：叹号
        line(L, cx, cy - h * 0.18f, cx, cy + h * 0.12f, h * 0.11f, K, true);
        arc(L, cx, cy + h * 0.27f, (int)(h * 0.06f) + 1, (int)(h * 0.06f) + 1, 0, 360, K);
        break;
    }
}

void uk_cam_paint(lv_layer_t *L, float cx, float cy, float h, int icon, int limit, bool roundel)
{
    if (icon >= 16) {  // 道路安全提示：黄三角 + 各自的图形
        tri(L, cx, cy - h * 0.48f, cx - h * 0.52f, cy + h * 0.42f, cx + h * 0.52f, cy + h * 0.42f, 0xFFC800);
        warn_glyph(L, cx, cy, h, icon);
        return;
    }
    if (roundel && limit > 0) {   // 测速带限速：红圈白底黑字（地图上的电子眼牌，G5）
        arc(L, cx, cy, (int)(h / 2), (int)(h / 2), 0, 360, 0xE02020);
        arc(L, cx, cy, (int)(h * 0.36f), (int)(h * 0.36f), 0, 360, 0xFFFFFF);
        char b[12];
        snprintf(b, sizeof b, "%d", limit);
        lv_draw_label_dsc_t t;
        lv_draw_label_dsc_init(&t);
        t.font = &font_lbl_msb_14;
        t.color = lv_color_black();
        t.align = LV_TEXT_ALIGN_CENTER;
        t.text = b;
        t.text_local = 1;
        int lh = lv_font_get_line_height(t.font);
        lv_area_t a = {(int)(cx - h / 2), (int)lroundf(cy - lh / 2.0f), (int)(cx + h / 2), (int)lroundf(cy + lh / 2.0f)};
        lv_draw_label(L, &t, &a);
        return;
    }
    // 电子眼：深色圆底 + 白色相机（机身 + 镜头）
    arc(L, cx, cy, (int)(h / 2), (int)(h / 2), 0, 360, 0x1E3A8A);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_white();
    d.radius = (int)(h * 0.06f);
    lv_area_t body = {(int)(cx - h * 0.3f), (int)(cy - h * 0.16f), (int)(cx + h * 0.3f), (int)(cy + h * 0.2f)};
    lv_draw_rect(L, &d, &body);
    lv_area_t top = {(int)(cx - h * 0.1f), (int)(cy - h * 0.25f), (int)(cx + h * 0.1f), (int)(cy - h * 0.14f)};
    lv_draw_rect(L, &d, &top);
    arc(L, cx, cy + h * 0.02f, (int)(h * 0.12f), (int)(h * 0.12f), 0, 360, 0x1E3A8A);
}

static void cam_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    camicon_t *c = lv_obj_get_user_data(o);
    lv_layer_t *L = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    float h = lv_area_get_height(&a), cx, cy;
    center_of(o, &cx, &cy);
    uk_cam_paint(L, cx, cy, h, c->icon, c->limit, false);
}

lv_obj_t *uk_cam_icon(lv_obj_t *p, int h, int x, int y)
{
    lv_obj_t *o = custom_obj(p, h, h, cam_draw, sizeof(camicon_t));
    lv_obj_add_event_cb(o, free_user_data, LV_EVENT_DELETE, NULL);
    lv_obj_align(o, LV_ALIGN_TOP_LEFT, x - h / 2, y - h / 2);
    return o;
}

void uk_cam_icon_set(lv_obj_t *o, int icon, int limit)
{
    camicon_t *c = lv_obj_get_user_data(o);
    if (c->icon == icon && c->limit == limit) return;
    c->icon = icon;
    c->limit = limit;
    lv_obj_invalidate(o);
}

// ================= 提示条、行程行 =================

const char *uk_hint(const ride_state_t *s, uint32_t *color)
{
    static char buf[32];
    if (s->reroute_ms && uk_now_ms - s->reroute_ms < 20000) {
        uk_anim_for(500);   // 点点点在动
        snprintf(buf, sizeof buf, "REROUTING%.*s", 1 + (int)((uk_now_ms / 400) % 3), "...");
        *color = 0xFF7A1A;
        return buf;
    }
    if (s->faster_ms && uk_now_ms - s->faster_ms < 30000) {
        uk_anim_for(1000);  // 到时自动收起
        snprintf(buf, sizeof buf, "FASTER ROUTE  -%dmin", s->faster_min);
        *color = 0x00FC00;
        return buf;
    }
    return NULL;
}

void uk_trip_text(const ride_state_t *s, char *eta, int ne, char *remain, int nr)
{
    snprintf(eta, ne, "%02d:%02d", (s->trip_eta / 100) % 24, s->trip_eta % 100);
    int m = s->trip_remain_m;
    if (m >= 100000) snprintf(remain, nr, "%dkm", m / 1000);
    else if (m >= 1000) snprintf(remain, nr, "%d.%dkm", m / 1000, (m % 1000) / 100);
    else snprintf(remain, nr, "%dm", m);
}

void uk_page_dots(lv_obj_t *p, int active)
{
    for (int i = 0; i < 3; i++) uk_dot(p, 4, i == active ? 0xFFFFFF : 0x424242, LV_ALIGN_TOP_MID, (i - 1) * 20, 440);
}
