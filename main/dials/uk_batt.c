// 公共电池图标（uk.h 里的 uk_batt*）。所有部件都是整数坐标的矩形，线框样式只在外壳圆角上有抗锯齿，
// 像素样式完全没有圆角（用切角表示圆角）。
//
// 几何（外壳高 hb）：
//   线宽 t = (hb + 5) / 8（8→1，11→2，14→2，20→3）
//   正极帽宽 t + 1、高约 45% hb（和 hb 同奇偶，上下正好居中）；LEFT 整个左右镜像（帽子在左，电量从右往左长）
//   POSTS 改成顶上两根极柱：t = (h + 3) / 8，极柱高 t + 1，外壳高 hb = h - t - 1
//   外壳和填充之间留 1 px（像素样式留 1 个像素单位 = t）
//   线框圆角 (hb + 2) / 4，至少 t
//   分格：格宽取整，除不尽的余数从外壳宽度里扣掉，整个图标在 w×h 里水平居中（最多偏 1 px）
#include "uk.h"

typedef struct {
    uint8_t style, n;                 // n = 格数，0 = 连续填充
    int16_t x0, y0, iw, ih, unit, gap, cell, w;
    bool mirror;
    int pct;
    uint32_t color, dim;
    lv_obj_t *shell;                  // 线框外壳（只有边框），像素样式为 NULL
    lv_obj_t *ink[6];                 // 和外壳同色的实心部件：正极帽 / 极柱 / 像素外壳四条边
    uint8_t n_ink;
    lv_obj_t *track;                  // 连续填充的暗色底，没有 dim 时为 NULL
    lv_obj_t *fill[4];
    lv_obj_t *num;                    // uk_batt_num 之后：框里的电量数字，不画填充
} batt_t;

static int mx(const batt_t *b, int x, int w)
{
    return b->mirror ? b->w - x - w : x;
}

static lv_obj_t *piece(const batt_t *b, lv_obj_t *p, int x, int y, int w, int h, int r, uint32_t c)
{
    return uk_box(p, w, h, r, c, 0, LV_ALIGN_TOP_LEFT, mx(b, x, w), y);
}

static void free_ud(lv_event_t *e)
{
    lv_free(lv_obj_get_user_data(lv_event_get_target(e)));
}

static bool has_dim(uint32_t dim)
{
    return dim != UK_BATT_NO_DIM;
}

lv_obj_t *uk_batt(lv_obj_t *p, int style, int w, int h, uint32_t color, uint32_t dim)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, w, h);
    batt_t *b = lv_malloc_zeroed(sizeof(batt_t));
    lv_obj_set_user_data(o, b);
    lv_obj_add_event_cb(o, free_ud, LV_EVENT_DELETE, NULL);

    int kind = style & 0x0F;
    bool posts = style & UK_BATT_POSTS;
    bool pixel = kind == UK_BATT_PIXEL;
    b->style = style;
    b->n = kind == UK_BATT_CELLS3 ? 3 : kind == UK_BATT_CELLS4 ? 4 : 0;
    b->color = color;
    b->dim = dim;
    b->pct = -1;
    b->w = w;
    b->mirror = style & UK_BATT_LEFT;

    int ph = 0, hb = h;
    int t = LV_CLAMP(1, (h + 5) / 8, 4);
    if (posts) {
        t = LV_CLAMP(1, (h + 3) / 8, 4);
        ph = t + 1;
        hb = h - ph;
    }
    int cw = posts ? 0 : pixel ? 2 * t : t + 1;   // 正极帽宽
    int bw = w - cw;                              // 外壳宽
    int pad = pixel ? 2 * t : t + 1;              // 外壳外缘到填充
    int iw = bw - 2 * pad, ih = hb - 2 * pad;
    int ox = 0;
    if (b->n) {
        b->gap = pixel ? t : t >= 3 ? 2 : 1;
        b->cell = LV_MAX(1, (iw - (b->n - 1) * b->gap) / b->n);
        int extra = iw - b->n * b->cell - (b->n - 1) * b->gap;
        if (extra > 0) {
            bw -= extra;
            iw -= extra;
            ox = extra / 2;
        }
    }
    b->unit = t;
    b->x0 = ox + pad;
    b->y0 = ph + pad;
    b->iw = iw;
    b->ih = ih;

    // 外壳
    if (pixel) {
        // 切角：四条边各让出一个像素单位，拐角空着
        b->ink[b->n_ink++] = piece(b, o, ox + t, ph, bw - 2 * t, t, 0, color);
        b->ink[b->n_ink++] = piece(b, o, ox + t, ph + hb - t, bw - 2 * t, t, 0, color);
        b->ink[b->n_ink++] = piece(b, o, ox, ph + t, t, hb - 2 * t, 0, color);
        b->ink[b->n_ink++] = piece(b, o, ox + bw - t, ph + t, t, hb - 2 * t, 0, color);
    } else {
        int r = LV_MAX(t, (hb + 2) / 4);
        b->shell = uk_box(o, bw, hb, r, 0, 0, LV_ALIGN_TOP_LEFT, mx(b, ox, bw), ph);
        lv_obj_set_style_bg_opa(b->shell, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_color(b->shell, lv_color_hex(color), 0);
        lv_obj_set_style_border_width(b->shell, t, 0);
    }

    // 正极帽 / 极柱
    if (posts) {
        int pw = LV_MAX(2, (bw + 2) / 5);
        int px = LV_MAX(t, (bw + 3) / 6);
        if (pixel) pw = (pw + t - 1) / t * t;
        b->ink[b->n_ink++] = piece(b, o, ox + px, 0, pw, ph, 0, color);
        b->ink[b->n_ink++] = piece(b, o, ox + bw - px - pw, 0, pw, ph, 0, color);
    } else {
        int ch = (hb * 9 + 10) / 20;
        if ((hb - ch) & 1) ch += (hb * 9 % 20 >= 10) ? -1 : 1;
        if (pixel) ch = LV_MAX(2 * t, ch / t * t + ((hb - ch / t * t) & 1));
        ch = LV_MAX(2, ch);
        int cy = ph + (hb - ch) / 2;
        if (!pixel && cw >= 3)   // 粗线：帽子外侧两角圆 1 px，内侧压进外壳边框里
            b->ink[b->n_ink++] = piece(b, o, ox + bw - 1, cy, cw + 1, ch, 1, color);
        else
            b->ink[b->n_ink++] = piece(b, o, ox + bw, cy, cw, ch, 0, color);
    }

    // 内部
    if (b->n) {
        for (int i = 0; i < b->n; i++)
            b->fill[i] = piece(b, o, b->x0 + i * (b->cell + b->gap), b->y0, b->cell, ih, 0, color);
    } else {
        if (has_dim(dim)) b->track = piece(b, o, b->x0, b->y0, iw, ih, 0, dim);
        b->fill[0] = piece(b, o, b->x0, b->y0, iw, ih, 0, color);
    }
    uk_batt_set(o, -1);
    return o;
}

static void paint(batt_t *b)
{
    if (b->shell) lv_obj_set_style_border_color(b->shell, lv_color_hex(b->color), 0);
    for (int i = 0; i < b->n_ink; i++) uk_bg(b->ink[i], b->color);
    if (b->num) {
        uk_color(b->num, b->color);
        if (b->pct < 0) uk_text(b->num, "--");
        else uk_text(b->num, "%d", b->pct);
        return;
    }
    if (b->track) uk_bg(b->track, b->dim);
    if (!b->n) {
        uk_bg(b->fill[0], b->color);
        return;
    }
    int lit = b->pct <= 0 ? 0 : (b->pct * b->n + 99) / 100;
    for (int i = 0; i < b->n; i++) {
        bool on = i < lit;
        uk_show(b->fill[i], on || has_dim(b->dim));
        uk_bg(b->fill[i], on ? b->color : has_dim(b->dim) ? b->dim : b->color);
    }
}

void uk_batt_set(lv_obj_t *o, int pct)
{
    batt_t *b = lv_obj_get_user_data(o);
    b->pct = pct < 0 ? -1 : LV_MIN(pct, 100);
    if (!b->n && !b->num) {
        int fw = b->pct <= 0 ? 0 : LV_MAX(1, (b->iw * b->pct + 50) / 100);
        if ((b->style & 0x0F) == UK_BATT_PIXEL && fw) fw = LV_MIN(b->iw, (fw + b->unit - 1) / b->unit * b->unit);
        uk_show(b->fill[0], fw > 0);
        if (fw) {
            lv_obj_set_width(b->fill[0], fw);
            lv_obj_set_x(b->fill[0], mx(b, b->x0, fw));
        }
    }
    paint(b);
}

void uk_batt_color(lv_obj_t *o, uint32_t color, uint32_t dim)
{
    batt_t *b = lv_obj_get_user_data(o);
    if (b->color == color && b->dim == dim) return;
    b->color = color;
    if (has_dim(b->dim) && has_dim(dim)) b->dim = dim;   // 建的时候没 dim 的，不再加暗色部件
    paint(b);
}

void uk_batt_num(lv_obj_t *o, const lv_font_t *f)
{
    batt_t *b = lv_obj_get_user_data(o);
    if (b->num) return;
    if (b->track) uk_show(b->track, false);
    for (int i = 0; i < 4; i++)
        if (b->fill[i]) uk_show(b->fill[i], false);
    // 数字居中在填充区（外壳里面），不是整个图标：正极帽那一侧不算
    b->num = uk_label(o, f, b->color, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_set_width(b->num, b->iw);
    lv_obj_set_style_text_align(b->num, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(b->num, mx(b, b->x0, b->iw), b->y0 + (b->ih - lv_font_get_line_height(f)) / 2);
    paint(b);
}

int uk_batt_pct_12v(bool ok, float v)
{
    if (!ok) return -1;
    int pct = (int)((v - 11.8f) * 125.0f + 0.5f);
    return LV_CLAMP(0, pct, 100);
}
