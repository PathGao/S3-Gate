// 汽车 · 十字梯形 G 值表。四条臂各是一架「梯子」（两根由短横档排成的轨道），中间方框四边是 0 刻度，
// 往外依次是中、端两档刻度。实时 G 值从中心沿对应的臂把横档点亮。三套配色，点一下屏幕切换：
//   0 = 黄：深蓝底，刻度 0 / 0.3 / 0.6，中心方框和点亮的横档是黄色；
//   1 = 白：黑底，刻度 0 / 0.5 / 1，细刻线，左上「G FORCE」；
//   2 = 红夜间：黑底红外圈，版面同 0，刻线白色。
// G 值来自 ride_state：上臂 = 加速、下臂 = 刹车、左右臂 = 横向，从 0 刻度往外点亮到当前 G 值（端刻度 = 0.6 g，
// 法拉利 1 g，超出全亮）。没有数据（has_g = false）时不点亮任何横档。不画峰值标记。
#include "uk.h"
#include "app.h"

#ifndef CAR_GCROSS_PAL
#define CAR_GCROSS_PAL 0
#endif

enum {
    CX = 233, CY = 238,      // 十字中心
    RAIL = 47,               // 轨道中线离臂中线
    RUNG = 15,               // 横档长（垂直于臂）
    D0 = 50, D1 = 111, D2 = 172,   // 0、中、端三档刻度离中心
};

typedef struct {
    uint32_t bg, rung, rung_major, lit, zero, mid, end, red, label, label0, cross, ring;
    int pitch, rung_w;       // 横档步进、粗细
    int zero_w, zero_dash;   // 0 刻度线粗细；zero_dash > 0 画成虚线（法拉利）
    int end_w;               // 端刻度白线粗细
    bool red_rung;           // 端刻度的红色：true = 轨道最外一根横档（法拉利），false = 端刻度线两头的红块
    const char *mid_sup, *end_txt, *end_sup;   // 中档「0⁵」的上标；端档文字和上标（「1」没有上标）
} pal_t;

static const pal_t PAL[3] = {
    {   // 0 黄
        .bg = 0x011829, .rung = 0x3E4454, .rung_major = 0x3E4454, .lit = 0xE8B040,
        .zero = 0xF2CF7A, .mid = 0x4A5060, .end = 0xEBD3E8, .red = 0xE0285A,
        .label = 0xEBD3E8, .label0 = 0xF4D58E, .cross = 0x586070, .ring = 0,
        .pitch = 5, .rung_w = 2, .zero_w = 6, .zero_dash = 0, .end_w = 4, .red_rung = false,
        .mid_sup = "3", .end_txt = "0", .end_sup = "6",
    },
    {   // 1 白（法拉利）
        .bg = 0x020202, .rung = 0x3A3A3A, .rung_major = 0x8A8A8A, .lit = 0xD8D88A,
        .zero = 0xDCDDB8, .mid = 0x3A3A3A, .end = 0xD8D8D8, .red = 0xC04040,
        .label = 0xD4D5D4, .label0 = 0xDCDDC4, .cross = 0x3C3C3C, .ring = 0,
        .pitch = 4, .rung_w = 1, .zero_w = 3, .zero_dash = 10, .end_w = 5, .red_rung = true,
        .mid_sup = "5", .end_txt = "1", .end_sup = NULL,
    },
    {   // 2 红夜间
        .bg = 0x000000, .rung = 0x3A3A3A, .rung_major = 0x3A3A3A, .lit = 0xF0F0F0,
        .zero = 0xF0F0F0, .mid = 0x505050, .end = 0xF0F0F0, .red = 0xC22448,
        .label = 0xF0F0F0, .label0 = 0xF0F0F0, .cross = 0x505050, .ring = 0xC22448,
        .pitch = 5, .rung_w = 2, .zero_w = 6, .zero_dash = 0, .end_w = 4, .red_rung = false,
        .mid_sup = "3", .end_txt = "0", .end_sup = "6",
    },
};

static int s_pal = CAR_GCROSS_PAL;
static lv_obj_t *s_root, *s_lad;   // s_lad：梯子层，G 值变了重画它
static DIAL_BSS ride_state_t s_last;

// 四条臂：上、右、下、左。(ax, ay) 是从中心往外的方向，(px, py) 是垂直方向
static const int AX[4] = {0, 1, 0, -1}, AY[4] = {-1, 0, 1, 0};

// 在臂 k 上画一块：沿臂 d0..d1，垂直方向 s0..s1（相对臂中线）
static void arm_rect(lv_layer_t *L, const lv_area_t *o, int k, int d0, int d1, int s0, int s1, uint32_t c)
{
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = lv_color_hex(c);
    int px = -AY[k], py = AX[k];   // 垂直方向
    int xa = CX + AX[k] * d0 + px * s0, ya = CY + AY[k] * d0 + py * s0;
    int xb = CX + AX[k] * d1 + px * s1, yb = CY + AY[k] * d1 + py * s1;
    lv_area_t a = {
        o->x1 + LV_MIN(xa, xb), o->y1 + LV_MIN(ya, yb),
        o->x1 + LV_MAX(xa, xb) - 1, o->y1 + LV_MAX(ya, yb) - 1,
    };
    lv_draw_rect(L, &r, &a);
}

// 横线（垂直于臂）两段，从 |s| = a 到 |s| = b，中间留给刻度字
static void bar_pair(lv_layer_t *L, const lv_area_t *o, int k, int d, int w, int a, int b, uint32_t c)
{
    arm_rect(L, o, k, d - w / 2, d - w / 2 + w, a, b, c);
    arm_rect(L, o, k, d - w / 2, d - w / 2 + w, -b, -a, c);
}

static void ladder_draw(lv_event_t *e)
{
    const pal_t *P = &PAL[s_pal];
    lv_layer_t *L = lv_event_get_layer(e);
    lv_area_t o;
    lv_obj_get_coords(lv_event_get_target_obj(e), &o);

    for (int k = 0; k < 4; k++) {
        // 两根轨道的横档：从方框外沿到端刻度
        // 这条臂方向的 G 分量 → 点亮到离中心多远（0 刻度到端刻度线性）
        float g = 0;
        if (s_last.has_g) g = AY[k] ? -AY[k] * s_last.g_lon : AX[k] * s_last.g_lat;
        int reach = D0 + (int)(g / (s_pal == 1 ? 1.0f : 0.6f) * (D2 - D0));
        for (int d = D0 + 4; d < D2 - 2; d += P->pitch) {
            uint32_t c = (s_pal == 1 && (d - D0) % 20 == 0) ? P->rung_major : P->rung;
            if (d + P->rung_w <= reach) c = P->lit;
            if (P->red_rung && d + P->pitch >= D2 - 2) c = P->red;
            for (int side = -1; side <= 1; side += 2) {
                int s = side * RAIL;
                arm_rect(L, &o, k, d, d + P->rung_w, s - RUNG / 2, s - RUNG / 2 + RUNG, c);
            }
        }
        // 0 刻度：方框的一条边
        if (P->zero_dash) {
            for (int s = 20; s + 6 <= RAIL + 2; s += P->zero_dash + 6)
                bar_pair(L, &o, k, D0, P->zero_w, s, s + P->zero_dash, P->zero);
        } else {
            bar_pair(L, &o, k, D0, P->zero_w, 22, RAIL - 6, P->zero);
        }
        // 中档：细灰线
        bar_pair(L, &o, k, D1, 2, 20, RAIL + 2, P->mid);
        // 端档：白线，轨道位置是红块
        if (P->red_rung) {
            bar_pair(L, &o, k, D2 + 3, P->end_w, 18, 36, P->end);
        } else if (AY[k]) {   // 上下臂：白线两头红块
            bar_pair(L, &o, k, D2, P->end_w, 22, RAIL - 7, P->end);
            bar_pair(L, &o, k, D2, 6, RAIL - 7, RAIL + 8, P->red);
        } else {              // 左右臂：只有白线，不画峰值标记
            bar_pair(L, &o, k, D2, P->end_w, 22, RAIL - 5, P->end);
        }
    }
    // 中心十字准线
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = lv_color_hex(P->cross);
    lv_area_t h = {o.x1 + CX - 22, o.y1 + CY - 1, o.x1 + CX + 21, o.y1 + CY};
    lv_area_t v = {o.x1 + CX - 1, o.y1 + CY - 22, o.x1 + CX, o.y1 + CY + 21};
    lv_draw_rect(L, &r, &h);
    lv_draw_rect(L, &r, &v);
}

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, t);
    return l;
}

// 刻度字：大数字，有上标时右上角一个小数字、右下一个小数点（「0.3」写成 0 加上标 3）
static void tick_label(lv_obj_t *p, int x, int y, const char *big, const char *sup, uint32_t c)
{
    const lv_font_t *f = s_pal == 1 ? &font_bcm_40 : &font_bc_40;   // 法拉利配色是细一档的 Medium
    if (!sup) {
        text_at(p, f, c, x, y, big);
        return;
    }
    text_at(p, f, c, x - 9, y, big);
    text_at(p, &font_rcb_21, c, x + 8, y - 6, sup);
    text_at(p, &font_rcb_21, c, x + 2, y + 8, ".");
}

static void build(lv_obj_t *p)
{
    const pal_t *P = &PAL[s_pal];
    s_root = p;
    uk_box(p, UK_W, UK_W, 0, P->bg, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    if (P->ring) {   // 红外圈带一圈暗红光晕
        uk_arc(p, 227, 16, 0, 360, 0x3A0812, 0x3A0812);
        uk_arc(p, 222, 6, 0, 360, P->ring, P->ring);
    }

    lv_obj_t *lad = lv_obj_create(p);
    lv_obj_remove_style_all(lad);
    lv_obj_remove_flag(lad, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(lad, UK_W, UK_W);
    lv_obj_add_event_cb(lad, ladder_draw, LV_EVENT_DRAW_MAIN, NULL);
    s_lad = lad;

    for (int k = 0; k < 4; k++) {
        tick_label(p, CX + AX[k] * D0, CY + AY[k] * D0, "0", NULL, P->label0);
        tick_label(p, CX + AX[k] * D1, CY + AY[k] * D1, "0", P->mid_sup, P->label);
        tick_label(p, CX + AX[k] * D2, CY + AY[k] * D2, P->end_txt, P->end_sup, P->label);
    }
    if (s_pal == 1) {
        text_at(p, &font_rjb_28, 0xB4B4B4, 124, 110, "G");
        text_at(p, &font_rjb_28, 0xB4B4B4, 124, 146, "FORCE");
    }
}

static void update(const ride_state_t *s)
{
    // 梯子在 ladder_draw 里按 s_last 的 G 值点亮
    s_last = *s;
    lv_obj_invalidate(s_lad);
}

static void create(lv_obj_t *p)
{
    build(p);
}

static void tap(int x, int y)
{
    (void)x;
    (void)y;
    s_pal = (s_pal + 1) % 3;
    lv_obj_clean(s_root);
    build(s_root);
    update(&s_last);
}

const dial_t dial_car_gcross = {"gcross", create, update, NULL, tap, DIAL_MAIN, &s_pal, 3};
