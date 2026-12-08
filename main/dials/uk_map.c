// 地图表盘共用的底图 + 路线绘制，说明见 uk_map.h。
#include "uk_map.h"
#include "s3ext.h"
#include "fx.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#endif

typedef struct {
    const uk_map_style_t *st;
    int what;                 // UK_MAP_BASE | UK_MAP_ROUTE，这次要画的
    int frame;
    float cx, cy;             // 本车（米），平滑后的（A9）
    float hdg;                // 朝向（度，0–360），平滑后的
    uint8_t seq;
    bool fc;                  // 这次画全彩帧（'M' type 5），否则四色底图
    uint8_t fc_why;           // 上次 mapfc_usable 的结果（变了打一行日志）
    uint16_t tok;             // 当前样式的样式号（G,MS），fmt 1 全彩帧要照这个样式画的才用
    uint16_t gtok;            // 当前样式的视角号（s3ext_mapstyle_gtok），fmt 2 全彩帧比这个：换配色不用等手机
    bool fc_old;              // 这次把上一帧（A8）也画上：新帧盖不到的像素从上一帧取
    float fck;                // 全彩帧屏幕一像素 = 图片几像素：平常 1；换表盘后新视角的帧还没到、先画旧视角那帧（过渡帧）时按比例尺算
    char ms[160];             // 上次回报的 G,MS
    // 位置平滑（A9，motonav.h mn_pose_t）：#p 的原值变了才算新定位
    mn_pose_t pose;
    bool raw_have;
    int raw_frame, raw_hdg;
    float raw_x, raw_y;
    // 查表（A12）：进表盘或样式变了才建，小表放在这块里（calloc 不到 16 KB，固件在内部 RAM）
    int16_t span_l[UK_W], span_r[UK_W];   // 圆内每行左右端（画布坐标），按地图对象里的行号查
    int span_r0, span_ox, span_oy, span_y1, span_h; // 建表时的半径、画布原点、对象顶边、行数；对不上就重建
    uint32_t fc_c888[256], fc_flat[256];  // 全彩帧调色板换好的颜色（0xRRGGBB、层格式）
    int fc_lut_key, fc_lut_bpp;           // 建表时的帧序号（fmt 1）、0x10000 + 样式号（fmt 2）或 0x1000000 + 样式号 << 8 + 帧序号
                                          // （fmt 3，混色表每帧不同）、层格式；-1 = 没建
    uint32_t fo_c888[256], fo_flat[256];  // 上一帧（A8）的：fmt 3 两帧的混色表不一样，各查各的
    int fo_lut_key, fo_lut_bpp;
    // 计时（实车看，docs/map-road-test.md）：一帧可能分几块画，按 gen 合成一帧
    uint32_t gen, t_gen;
    int64_t t_cur;
    // 叠加（G5、G8、G16，uk_map.h uk_map_ovl_t）：只有 st->ovl 的表盘才从 ride_state 拷进来，map_draw 里画
    mn_cams_t cams;
    mn_traf_t traf;
    bool clean, curve, cruise;
    bool fx;                  // 特效（fx.c）正在放：叠加不画
} map_t;

// G,MS：s3link.c（固件）/ preview.c（预览）实现，回报给手机，手机照它出全彩帧
void s3link_report_mapstyle(const char *line);
// 地图订阅（G,MS）只在两处变：地图对象建好、样式变了（换配色）时报它的样式；app.c 建完一个表盘发现没有地图对象时报 G,MS,0。
// 地图对象删掉时不报：换表盘时先删旧的再建新的，删的时候报 0 会让手机先停出图再起（S1 排查时发现的「先停再起」）。
// 进菜单（选择页、主页）也不报：订阅留着，回到地图表盘马上有帧
static mapfc_sub_t s_sub = {"G,MS,0", 0};

static void tell(const char *line)
{
    if (!line) return;
#ifdef ESP_PLATFORM
    ESP_LOGI("map", "地图订阅：%.48s", line);
#endif
    s3link_report_mapstyle(line);
}

void uk_map_dial_begin(void) { mapfc_sub_begin(&s_sub); }

void uk_map_dial_end(void)
{
    char b[16];
    uint16_t t;
    if (s3ext_fmt_mapstyle(b, sizeof b, NULL, &t) > 0) tell(mapfc_sub_end(&s_sub, b));
}

// 样式变了（换表盘、换配色）就回报一次，样式号记进 M->tok
static void report_style(map_t *M)
{
    const uk_map_style_t *st = M->st;
    s3_mapstyle_t ms = {st->x, st->y, st->w, st->h, st->clip_r, st->car_x, st->car_y, st->m_px,
                        {st->col[0], st->col[1], st->col[2], st->col[3]}, st->off, st->route, st->edge, st->passed,
                        st->route_w, st->edge_w, st->passed_w, st->show_passed, st->dest};
    char b[sizeof M->ms];
    if (s3ext_fmt_mapstyle(b, sizeof b, &ms, &M->tok) <= 0) return;
    M->gtok = s3ext_mapstyle_gtok(&ms);
    if (strcmp(b, M->ms) == 0) return;
    memcpy(M->ms, b, sizeof b);
    tell(mapfc_sub_style(&s_sub, b));
}

// ---- 屏幕和地图平面之间的换算：车头朝上，车在 (car_x, car_y) ----
// 平面坐标 x 向东、y 向北（米）。屏幕上右 = rx，前 = fy：
//   东 = fy·sinθ + rx·cosθ，北 = fy·cosθ − rx·sinθ（θ = 朝向，正北 0 顺时针）
typedef struct {
    float s, sn, cs;          // 每像素米数、sinθ、cosθ
    float ox, oy;             // 画布原点的绝对坐标
    float car_x, car_y;       // 车的绝对坐标
    float cx, cy;
} view_t;

static view_t view_of(const map_t *M, const lv_area_t *a)
{
    const uk_map_style_t *st = M->st;
    float th = M->hdg * 3.14159265f / 180.0f;
    view_t v = {st->m_px, sinf(th), cosf(th), (float)(a->x1 - st->x), (float)(a->y1 - st->y), 0, 0, M->cx, M->cy};
    v.car_x = v.ox + st->car_x;
    v.car_y = v.oy + st->car_y;
    return v;
}

static void to_screen(const view_t *v, float X, float Y, float *sx, float *sy)
{
    float dE = X - v->cx, dN = Y - v->cy;
    float rx = dE * v->cs - dN * v->sn, fy = dE * v->sn + dN * v->cs;
    *sx = v->car_x + rx / v->s;
    *sy = v->car_y - fy / v->s;
}

// ---- 底图：按像素直接写进这一层的缓冲 ----
// LVGL 的绘制任务是排队异步执行的。先把这一层已经排着的任务（表盘底色等）做完，再写像素；
// 之后加的任务（路线、车标、文字）照常排在后面，盖在地图上。
static void flush_layer(lv_layer_t *L)
{
    for (;;) {
        lv_draw_dispatch();
        if (!L->draw_task_head) break;
        lv_draw_dispatch_wait_for_request();
    }
}

static uint32_t rgb(uint32_t c) { return c & 0xFFFFFF; }

static bool intersect(lv_area_t *o, const lv_area_t *a, const lv_area_t *b)
{
    o->x1 = LV_MAX(a->x1, b->x1);
    o->y1 = LV_MAX(a->y1, b->y1);
    o->x2 = LV_MIN(a->x2, b->x2);
    o->y2 = LV_MIN(a->y2, b->y2);
    return o->x1 <= o->x2 && o->y1 <= o->y2;
}

// 一个像素写进层缓冲。c：bpp 2 时是 RGB565，否则 0xRRGGBB
static inline void put_px(uint8_t *dst, int k, int bpp, uint32_t c)
{
    if (bpp == 2) {
        ((uint16_t *)dst)[k] = (uint16_t)c;
    } else {
        uint8_t *q = dst + k * bpp;
        q[0] = c & 0xFF;
        q[1] = (c >> 8) & 0xFF;
        q[2] = (c >> 16) & 0xFF;
        if (bpp == 4) q[3] = 0xFF;
    }
}

// 四个 0xRRGGBB 按 (fu, fv)（0–255）双线性混色，返回 bpp 对应的格式
static inline uint32_t blend4(uint32_t p0, uint32_t p1, uint32_t p2, uint32_t p3, uint32_t fu, uint32_t fv, int bpp)
{
    uint32_t w0 = (256 - fu) * (256 - fv), w1 = fu * (256 - fv), w2 = (256 - fu) * fv, w3 = fu * fv;
    uint32_t r = ((p0 >> 16 & 0xFF) * w0 + (p1 >> 16 & 0xFF) * w1 + (p2 >> 16 & 0xFF) * w2 + (p3 >> 16 & 0xFF) * w3) >> 16;
    uint32_t g = ((p0 >> 8 & 0xFF) * w0 + (p1 >> 8 & 0xFF) * w1 + (p2 >> 8 & 0xFF) * w2 + (p3 >> 8 & 0xFF) * w3) >> 16;
    uint32_t b = ((p0 & 0xFF) * w0 + (p1 & 0xFF) * w1 + (p2 & 0xFF) * w2 + (p3 & 0xFF) * w3) >> 16;
    return bpp == 2 ? (r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3 : r << 16 | g << 8 | b;
}

// 四色底图的取样器：屏幕像素 → 底图坐标（16.16 定点），每往右一像素加 (ix, iy)
typedef struct {
    const uint8_t *px;        // NULL = 没有四色底图，一律当底图外。分块存（motonav_raster_off）
    int W, H, stride;
    uint32_t lut[5], c888[5]; // 0–3 四类，4 = 底图外
    int32_t ix, iy;
    float u_car, v_car, dux, dvx, duy, dvy;
} samp4_t;

static void samp4_init(samp4_t *S, const map_t *M, const mn_map_t *mp, const view_t *v, int bpp)
{
    const uk_map_style_t *st = M->st;
    for (int i = 0; i < 5; i++) {
        uint32_t c = rgb(i < 4 ? st->col[i] : st->off);
        S->c888[i] = c;
        S->lut[i] = bpp == 2 ? lv_color_to_u16(lv_color_hex(c)) : c;
    }
    S->px = NULL;
    S->W = S->H = 0;
    S->ix = S->iy = 0;
    S->u_car = S->v_car = S->dux = S->dvx = S->duy = S->dvy = 0;
    if (!mp->have || mp->r.frame != M->frame) return;
    const mn_raster_t *r = &mp->r;
    float mpp = r->mpp_mm / 1000.0f;
    // 屏幕点 (sx, sy)（像素中心）→ 图片坐标 u = (X - x0)/mpp, v = (y0 - Y)/mpp（协议 2.15）
    S->dux = v->s * v->cs / mpp;
    S->dvx = v->s * v->sn / mpp;     // sx 加 1
    S->duy = -v->s * v->sn / mpp;
    S->dvy = v->s * v->cs / mpp;     // sy 加 1
    S->u_car = (v->cx - r->x0) / mpp;
    S->v_car = (r->y0 - v->cy) / mpp;
    // 离底图 10 km 以外（定点数会溢出）当没有底图
    float lim = 10000.0f / mpp;
    if (!(S->u_car > -lim && S->u_car < r->w + lim && S->v_car > -lim && S->v_car < r->h + lim)) return;
    S->px = mp->px;
    S->W = r->w;
    S->H = r->h;
    S->stride = motonav_raster_stride(r->w);
    S->ix = (int32_t)lroundf(S->dux * 65536);
    S->iy = (int32_t)lroundf(S->dvx * 65536);
}

// 四色底图第 u 列第 v 行的类别，图外 4
static inline int samp4_cls(const samp4_t *S, int32_t u, int32_t v)
{
    if ((uint32_t)u >= (uint32_t)S->W || (uint32_t)v >= (uint32_t)S->H) return 4;
    return (S->px[motonav_raster_off(S->W, S->H, u, v)] >> ((u & 3) * 2)) & 3;
}

// 边缘平滑：取样点四周 2×2 个图片像素，四个同类直接查表；不同类按到四个像素中心的距离混色（双线性），
// 路边、水边就是一像素宽的渐变，不是台阶。(u, w) 已经减过半个像素，整数部分是左上那个像素
static inline uint32_t samp4_px(const samp4_t *S, int32_t u, int32_t w, int bpp)
{
    if (!S->px) return S->lut[4];
    int32_t u0 = u >> 16, v0 = w >> 16;   // 负数算术右移，出界的当底图外
    int c0, c1, c2, c3;
    if ((uint32_t)u0 < (uint32_t)(S->W - 1) && (uint32_t)v0 < (uint32_t)(S->H - 1) && (u0 & 15) != 15 && (v0 & 15) != 15) {
        // 四个都在图里、在同一块里（15/16 的情况）：一次算出块里的位置，右边、下边按块里的行宽走
        int bb = (u0 >> 2) & ~3;
        int tw = S->stride - bb < 4 ? S->stride - bb : 4;
        const uint8_t *q = S->px + motonav_raster_off(S->W, S->H, u0, v0);
        int sh = (u0 & 3) * 2, sh1 = sh + 2;
        const uint8_t *q1 = q;
        if (sh1 == 8) {
            q1 = q + 1;
            sh1 = 0;
        }
        c0 = (q[0] >> sh) & 3;
        c1 = (q1[0] >> sh1) & 3;
        c2 = (q[tw] >> sh) & 3;
        c3 = (q1[tw] >> sh1) & 3;
    } else {
        c0 = samp4_cls(S, u0, v0);
        c1 = samp4_cls(S, u0 + 1, v0);
        c2 = samp4_cls(S, u0, v0 + 1);
        c3 = samp4_cls(S, u0 + 1, v0 + 1);
    }
    if (c0 == c1 && c0 == c2 && c0 == c3) return S->lut[c0];
    return blend4(S->c888[c0], S->c888[c1], S->c888[c2], S->c888[c3], (uint32_t)(u >> 8) & 0xFF, (uint32_t)(w >> 8) & 0xFF, bpp);
}

// 这一层要写的格式。返回每像素字节数，0 = 不画
static int layer_bpp(lv_layer_t *L)
{
    lv_color_format_t cf = L->draw_buf ? L->draw_buf->header.cf : LV_COLOR_FORMAT_UNKNOWN;
    return cf == LV_COLOR_FORMAT_RGB565 ? 2 : cf == LV_COLOR_FORMAT_RGB888 ? 3
         : (cf == LV_COLOR_FORMAT_ARGB8888 || cf == LV_COLOR_FORMAT_XRGB8888) ? 4 : 0;
}

// 圆内每行的左右端（A12 查表）：clip_r > 0 时只画圆内。进表盘、换样式、对象挪了才重算，以前每块每行一个 sqrtf。
// 算法和以前逐行算的一样（同样的浮点式子），画面不变
static void span_build(map_t *M, const view_t *v, int y1, int h)
{
    const uk_map_style_t *st = M->st;
    int ox = (int)v->ox, oy = (int)v->oy;
    if (h > UK_W) h = UK_W;
    if (M->span_r0 == st->clip_r && M->span_ox == ox && M->span_oy == oy && M->span_y1 == y1 && M->span_h == h) return;
    M->span_r0 = st->clip_r;
    M->span_ox = ox;
    M->span_oy = oy;
    M->span_y1 = y1;
    M->span_h = h;
    float ccx = v->ox + UK_C, ccy = v->oy + UK_C, rr = (float)st->clip_r;
    for (int i = 0; i < h; i++) {
        int y = y1 + i;   // 画布坐标（地图对象的第 i 行）
        float dy = y + 0.5f - ccy;
        if (fabsf(dy) >= rr) {
            M->span_l[i] = 1;
            M->span_r[i] = 0;
            continue;
        }
        float hh = sqrtf(rr * rr - dy * dy);
        M->span_l[i] = (int16_t)(int)ceilf(ccx - hh - 0.5f);
        M->span_r[i] = (int16_t)(int)floorf(ccx + hh - 0.5f);
    }
}

// 全彩帧调色板换成两种颜色（A12 查表）：fmt 1 换帧、fmt 2 换样式（表盘、配色）、fmt 3 换帧或换样式，或者换层格式才重算。
// 结果写进 c888、flat，*key、*kbpp 是这份表的记号
static void fc_lut_into(map_t *M, const mapfc_t *f, int bpp, uint32_t *c888, uint32_t *flat, int *kkey, int *kbpp)
{
    uint8_t fmt = f->h.fmt;
    int key = fmt == MAPFC_FMT_CLS4_DEFLATE ? 0x10000 + M->tok
            : fmt == MAPFC_FMT_MIX8_DEFLATE ? 0x1000000 + (M->tok << 8) + f->seq : f->seq;
    if (*kkey == key && *kbpp == bpp) return;
    *kkey = key;
    *kbpp = bpp;
    uint16_t pal[256];
    if (mapfc_classy(fmt)) {
        const uk_map_style_t *st = M->st;
        uint32_t c[MAPFC_NCLS], m[256];
        mapfc_cls_pal(st->col, st->route, st->edge, st->passed, st->bld_roof, st->bld_side, c);
        int n = fmt == MAPFC_FMT_MIX8_DEFLATE ? f->h.ncol : 0;
        if (n) mapfc_mix_pal(c, f->pal, n, m);
        for (int i = 0; i < 256; i++) pal[i] = n ? (i < n ? mapfc_to565(m[i]) : 0) : (i < MAPFC_NCLS ? mapfc_to565(c[i]) : 0);
    } else {
        memcpy(pal, f->pal, sizeof pal);
    }
    for (int i = 0; i < 256; i++) {
        uint16_t p = pal[i];
        uint32_t r = (p >> 11) & 0x1F, g = (p >> 5) & 0x3F, b = p & 0x1F;
        c888[i] = (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
        flat[i] = bpp == 2 ? p : c888[i];
    }
}

static void fc_lut(map_t *M, const mapfc_t *f, int bpp) { fc_lut_into(M, f, bpp, M->fc_c888, M->fc_flat, &M->fc_lut_key, &M->fc_lut_bpp); }

// ---- 一次底图取样的全部参数（A5：两个核各画一半的行，参数只读，各写各的行）----
typedef struct {
    uint8_t *buf;             // 层缓冲
    uint32_t stride;          // 每行字节
    int bpp, bx, by;          // 每像素字节；缓冲左上角的画布坐标
    int x1, x2;               // 这次要画的列（已裁到这一块）
    const int16_t *sl, *sr;   // 圆内每行左右端，按 y - sy 查；NULL = 不裁圆
    int sy;
    float car_x, car_y;       // 车的画布坐标
    samp4_t S;
    // 全彩帧
    bool fc;
    bool cls;                 // fmt 2：每像素 4 位（mapfc_idx）
    const uint8_t *px;        // 分块存（mapfc_tile_off）
    int W, H;
    const uint32_t *c888, *flat;
    mapfc_xf_t xf;
    int32_t fix, fiy;
    // 上一帧（A8，fmt 2、3）：新帧盖不到的像素从它取。opx 为 NULL 不用。ocls：上一帧每像素 4 位；oc888、oflat 它的颜色表
    const uint8_t *opx;
    bool ocls;
    const uint32_t *oc888, *oflat;
    int OW, OH;
    mapfc_xf_t oxf;
    // 像素风（A11）：block = 3 时 3×3 屏幕像素当一个大像素，格子从 (gx, gy) 起
    int block, gx, gy;
} job_t;

static inline bool job_span(const job_t *J, int y, int *xa, int *xb)
{
    *xa = J->x1;
    *xb = J->x2;
    if (!J->sl) return true;
    int l = J->sl[y - J->sy], r = J->sr[y - J->sy];
    if (l > *xa) *xa = l;
    if (r < *xb) *xb = r;
    return *xa <= *xb;
}

static inline uint8_t *job_row(const job_t *J, int x, int y)
{
    return J->buf + (size_t)J->stride * (y - J->by) + (size_t)J->bpp * (x - J->bx);
}

static inline uint8_t px_at(const uint8_t *px, bool cls, size_t off)
{
    return cls ? (px[off >> 1] >> ((off & 1) << 2)) & 15 : px[off];
}

// 一帧双线性：(u, w) 已减半个像素。在帧里写 *c 返回 true
static inline bool frame_px(const job_t *J, const uint8_t *px, bool cls, const uint32_t *c888, const uint32_t *flat, int W, int H,
                            int32_t u, int32_t w, uint32_t *c)
{
    int32_t u0 = u >> 16, v0 = w >> 16;
    if (!((uint32_t)u0 < (uint32_t)(W - 1) && (uint32_t)v0 < (uint32_t)(H - 1))) return false;
    uint8_t i0, i1, i2, i3;
    if ((u0 & 15) != 15 && (v0 & 15) != 15) {   // 四个在同一块里：右边 +1，下边 + 块宽
        int ub = u0 & ~15, tw = W - ub < 16 ? W - ub : 16;
        size_t o = mapfc_tile_off(W, H, u0, v0);
        if (cls) {
            i0 = px_at(px, true, o);
            i1 = px_at(px, true, o + 1);
            i2 = px_at(px, true, o + tw);
            i3 = px_at(px, true, o + tw + 1);
        } else {
            const uint8_t *q = px + o;
            i0 = q[0];
            i1 = q[1];
            i2 = q[tw];
            i3 = q[tw + 1];
        }
    } else {
        i0 = px_at(px, cls, mapfc_tile_off(W, H, u0, v0));
        i1 = px_at(px, cls, mapfc_tile_off(W, H, u0 + 1, v0));
        i2 = px_at(px, cls, mapfc_tile_off(W, H, u0, v0 + 1));
        i3 = px_at(px, cls, mapfc_tile_off(W, H, u0 + 1, v0 + 1));
    }
    *c = i0 == i1 && i0 == i2 && i0 == i3
             ? flat[i0]
             : blend4(c888[i0], c888[i1], c888[i2], c888[i3], (uint32_t)(u >> 8) & 0xFF, (uint32_t)(w >> 8) & 0xFF, J->bpp);
    return true;
}

// 全彩帧双线性：(u, w) 已减半个像素；新帧外面先找上一帧 (ou, ow)，再外面四色补
static inline uint32_t fc_px(const job_t *J, int32_t u, int32_t w, int32_t ou, int32_t ow, int32_t u4, int32_t w4)
{
    uint32_t c;
    if (frame_px(J, J->px, J->cls, J->c888, J->flat, J->W, J->H, u, w, &c)) return c;
    if (J->opx && frame_px(J, J->opx, J->ocls, J->oc888, J->oflat, J->OW, J->OH, ou, ow, &c)) return c;
    return samp4_px(&J->S, u4, w4, J->bpp);   // 全彩帧外面：四色补
}

// 一行：从 xa 到 xb 逐像素双线性（以前的画法）
static void row_smooth(const job_t *J, int y, int xa, int xb)
{
    const samp4_t *S = &J->S;
    float dx = xa + 0.5f - J->car_x, dy = y + 0.5f - J->car_y;
    int32_t u4 = (int32_t)lroundf((S->u_car + dx * S->dux + dy * S->duy - 0.5f) * 65536);
    int32_t w4 = (int32_t)lroundf((S->v_car + dx * S->dvx + dy * S->dvy - 0.5f) * 65536);
    uint8_t *dst = job_row(J, xa, y);
    int n = xb - xa + 1, bpp = J->bpp;
    if (!J->fc) {
        for (int k = 0; k < n; k++, u4 += S->ix, w4 += S->iy) put_px(dst, k, bpp, samp4_px(S, u4, w4, bpp));
        return;
    }
    const mapfc_xf_t *xf = &J->xf;
    int32_t u = (int32_t)lroundf((xf->cu + dx * xf->cs - dy * xf->sn - 0.5f) * 65536);
    int32_t w = (int32_t)lroundf((xf->cv + dx * xf->sn + dy * xf->cs - 0.5f) * 65536);
    int32_t ou = 0, ow = 0, oix = 0, oiy = 0;
    if (J->opx) {   // 上一帧和新帧转的角度一样（都按现在的朝向转），每往右一像素的步长相同
        const mapfc_xf_t *o = &J->oxf;
        ou = (int32_t)lroundf((o->cu + dx * o->cs - dy * o->sn - 0.5f) * 65536);
        ow = (int32_t)lroundf((o->cv + dx * o->sn + dy * o->cs - 0.5f) * 65536);
        oix = (int32_t)lroundf(o->cs * 65536);
        oiy = (int32_t)lroundf(o->sn * 65536);
    }
    for (int k = 0; k < n; k++, u += J->fix, w += J->fiy, ou += oix, ow += oiy, u4 += S->ix, w4 += S->iy)
        put_px(dst, k, bpp, fc_px(J, u, w, ou, ow, u4, w4));
}

// 像素风一个大像素的颜色：格子中心最近的那个图片像素，不混色（大像素边缘要硬）。(cx, cy) 是格子中心的画布坐标
static uint32_t block_color(const job_t *J, float cx, float cy)
{
    const samp4_t *S = &J->S;
    float dx = cx - J->car_x, dy = cy - J->car_y;
    if (J->fc) {
        const mapfc_xf_t *xf = &J->xf;
        int32_t u = (int32_t)floorf(xf->cu + dx * xf->cs - dy * xf->sn);
        int32_t w = (int32_t)floorf(xf->cv + dx * xf->sn + dy * xf->cs);
        if ((uint32_t)u < (uint32_t)J->W && (uint32_t)w < (uint32_t)J->H)
            return J->flat[px_at(J->px, J->cls, mapfc_tile_off(J->W, J->H, u, w))];
        if (J->opx) {
            const mapfc_xf_t *o = &J->oxf;
            u = (int32_t)floorf(o->cu + dx * o->cs - dy * o->sn);
            w = (int32_t)floorf(o->cv + dx * o->sn + dy * o->cs);
            if ((uint32_t)u < (uint32_t)J->OW && (uint32_t)w < (uint32_t)J->OH)
                return J->oflat[px_at(J->opx, J->ocls, mapfc_tile_off(J->OW, J->OH, u, w))];
        }
    }
    if (!S->px) return S->lut[4];
    float u = S->u_car + dx * S->dux + dy * S->duy, w = S->v_car + dx * S->dvx + dy * S->dvy;
    if (!(u > -1e6f && u < 1e6f && w > -1e6f && w < 1e6f)) return S->lut[4];
    return S->lut[samp4_cls(S, (int32_t)floorf(u), (int32_t)floorf(w))];
}

// 像素风：[xa, xb] 按 3 列一格填，格子行从 yb 起（格子中心在 yb + 1.5）
static void row_blocks(const job_t *J, uint8_t *dst, int xa, int xb, int yb)
{
    const int B = J->block;
    int x = xa;
    while (x <= xb) {
        int bx = x - (x - J->gx) % B, e = bx + B - 1 < xb ? bx + B - 1 : xb;
        uint32_t c = block_color(J, bx + B / 2.0f, yb + B / 2.0f);
        for (; x <= e; x++) put_px(dst, x - xa, J->bpp, c);
    }
}

// 画 [y0, y1) 这些行。两个核可以同时各画一段：只读 J 和地图数据，只写自己这几行的层缓冲
static void job_rows(const job_t *J, int y0, int y1)
{
    if (J->block <= 1) {
        for (int y = y0; y < y1; y++) {
            int xa, xb;
            if (job_span(J, y, &xa, &xb)) row_smooth(J, y, xa, xb);
        }
        return;
    }
    // 像素风（A11）：每格的第一行逐格算，下面两行从上一行整段拷（圆边上这一行比上一行宽的那点另算）
    const int B = J->block;
    int pa = 1, pb = 0;   // 上一行画了的范围（这一段里），pa > pb = 没有
    for (int y = y0; y < y1; y++) {
        int xa, xb;
        if (!job_span(J, y, &xa, &xb)) {
            pa = 1;
            pb = 0;
            continue;
        }
        int r = (y - J->gy) % B, yb = y - r;
        uint8_t *dst = job_row(J, xa, y);
        int ca = xa > pa ? xa : pa, cb = xb < pb ? xb : pb;
        if (r == 0 || ca > cb) {
            row_blocks(J, dst, xa, xb, yb);
        } else {
            memcpy(job_row(J, ca, y), job_row(J, ca, y - 1), (size_t)(cb - ca + 1) * J->bpp);
            if (xa < ca) row_blocks(J, dst, xa, ca - 1, yb);
            if (cb < xb) row_blocks(J, job_row(J, cb + 1, y), cb + 1, xb, yb);
        }
        pa = xa;
        pb = xb;
    }
}

// ---- 双核（A5）：LVGL 任务在核 1（disp.c），推屏和蓝牙在核 0。地图取样按行分两半，核 1 画下半、
// 常驻的辅助任务在核 0 画上半；两边只写各自那几行的层缓冲，不碰 LVGL 对象。辅助任务优先级 5，比推屏（6）低：
// 推屏一旦开始写显存就有期限（超过约两遍扫描 32.7 ms 就撕裂），以前 7 比推屏高，推屏中途被抢走一整块取样时间，
// 斜装时一帧推屏拉长到 59–80 ms。推屏多数时间在等 DMA，让出的空当足够这里画；任意角度推屏算得满的时候，
// 底图晚一点画完、这一帧晚一点出，不撕裂（2026-12-08，D2）。蓝牙任务优先级更高，照样先跑
#define SPLIT_MIN_ROWS 32    // 这么多行以下不分（分派的开销不值）
#ifdef ESP_PLATFORM
#define SPLIT_AB 1           // 实车对比用：每 LOG_FRAMES 帧在单核、双核之间换一次，日志里两种各一行；量完改 0 一直用双核
static TaskHandle_t s_help;
static SemaphoreHandle_t s_go, s_done;
static const job_t *volatile s_hjob;
static volatile int s_hy0, s_hy1;
static bool s_split = true;

static void help_task(void *arg)
{
    for (;;) {
        xSemaphoreTake(s_go, portMAX_DELAY);
        job_rows(s_hjob, s_hy0, s_hy1);
        xSemaphoreGive(s_done);
    }
}

static void help_init(void)
{
    if (s_help) return;
    s_go = xSemaphoreCreateBinary();
    s_done = xSemaphoreCreateBinary();
    if (!s_go || !s_done || xTaskCreatePinnedToCore(help_task, "map2", 4096, NULL, 5, &s_help, 0) != pdPASS) {
        s_help = NULL;
        ESP_LOGW("map", "第二个核的取样任务建不起来，只用一个核");
    }
}
#endif

// 分界线：像素风对齐到格子，辅助那一半的第一行正好是格子的第一行
static int split_mid(const job_t *J, int y0, int y1)
{
    int mid = (y0 + y1) / 2;
    if (J->block > 1) mid -= (mid - J->gy) % J->block;
    return mid > y0 ? mid : y0;
}

static void run_job(const job_t *J, int y0, int y1)
{
    if (y1 - y0 < SPLIT_MIN_ROWS) {
        job_rows(J, y0, y1);
        return;
    }
    int mid = split_mid(J, y0, y1);
#ifdef ESP_PLATFORM
    if (s_help && s_split) {
        s_hjob = J;
        s_hy0 = y0;
        s_hy1 = mid;
        xSemaphoreGive(s_go);
        job_rows(J, mid, y1);
        xSemaphoreTake(s_done, portMAX_DELAY);
        return;
    }
#endif
    // 单核（预览、或者对比时）：同样分两段先后画，预览出的图就是双核时的结果
    job_rows(J, y0, mid);
    job_rows(J, mid, y1);
}

// 底图（四色或全彩帧）画进这一层。全彩帧（'M' type 5）：屏幕和图片一比一，按 mapfc_xform 转、平移；
// 图片外面那一点用四色底图补（转弯时新帧还没到，只有圆边一小条是四色的）。路线手机已经画在图上，这里不画
static void draw_base(lv_layer_t *L, const lv_area_t *a, map_t *M, const mn_map_t *mp, bool fc)
{
    lv_area_t clip;
    if (!intersect(&clip, a, &L->_clip_area)) return;
    int bpp = layer_bpp(L);
    if (!bpp) return;   // 其他格式的层（不该出现）：不画，露出表盘底色
    flush_layer(L);
#ifdef ESP_PLATFORM
    int64_t t0 = esp_timer_get_time();
#endif
    const uk_map_style_t *st = M->st;
    view_t v = view_of(M, a);
    job_t J = {0};
    J.buf = L->draw_buf->data;
    J.stride = L->draw_buf->header.stride;
    J.bpp = bpp;
    J.bx = L->buf_area.x1;
    J.by = L->buf_area.y1;
    J.x1 = clip.x1;
    J.x2 = clip.x2;
    if (st->clip_r > 0) {
        span_build(M, &v, a->y1, lv_area_get_height(a));
        J.sl = M->span_l;
        J.sr = M->span_r;
        J.sy = a->y1;
    }
    J.car_x = v.car_x;
    J.car_y = v.car_y;
    samp4_init(&J.S, M, mp, &v, bpp);
    if (fc) {
        const mapfc_t *f = &mp->fc;
        fc_lut(M, f, bpp);
        J.fc = true;
        J.cls = f->h.fmt == MAPFC_FMT_CLS4_DEFLATE;
        J.px = f->px;
        J.W = f->h.w;
        J.H = f->h.h;
        J.c888 = M->fc_c888;
        J.flat = M->fc_flat;
        mapfc_xform_k(&f->h, M->cx, M->cy, M->hdg, M->fck, &J.xf);
        J.fix = (int32_t)lroundf(J.xf.cs * 65536);
        J.fiy = (int32_t)lroundf(J.xf.sn * 65536);
        const mapfc_t *o = &mp->fc_old;
        if (M->fc_old && M->fck == 1 && mapfc_classy(f->h.fmt) && o->have && mapfc_classy(o->h.fmt) && o->px &&
            o->h.tok == f->h.tok && o->h.frame == f->h.frame) {
            fc_lut_into(M, o, bpp, M->fo_c888, M->fo_flat, &M->fo_lut_key, &M->fo_lut_bpp);
            J.opx = o->px;
            J.ocls = o->h.fmt == MAPFC_FMT_CLS4_DEFLATE;
            J.oc888 = M->fo_c888;
            J.oflat = M->fo_flat;
            J.OW = o->h.w;
            J.OH = o->h.h;
            mapfc_xform(&o->h, M->cx, M->cy, M->hdg, &J.oxf);
        }
    }
    J.block = st->block > 1 ? st->block : 1;
    J.gx = a->x1;
    J.gy = a->y1;
    run_job(&J, clip.y1, clip.y2 + 1);
#ifdef ESP_PLATFORM
    M->t_cur += esp_timer_get_time() - t0;
#endif
}

// ---- 路线 ----
// 线段裁到圆内（clip_r > 0）。返回 false = 整段在圆外
static bool clip_circle(float *x0, float *y0, float *x1, float *y1, float cx, float cy, float r)
{
    float dx = *x1 - *x0, dy = *y1 - *y0, fx = *x0 - cx, fy = *y0 - cy;
    float a = dx * dx + dy * dy, b = 2 * (fx * dx + fy * dy), c = fx * fx + fy * fy - r * r;
    if (a < 1e-6f) return c <= 0;
    float disc = b * b - 4 * a * c;
    if (disc <= 0) return false;
    float sq = sqrtf(disc), t0 = (-b - sq) / (2 * a), t1 = (-b + sq) / (2 * a);
    if (t0 < 0) t0 = 0;
    if (t1 > 1) t1 = 1;
    if (t0 >= t1) return false;
    float ax = *x0 + dx * t0, ay = *y0 + dy * t0;
    *x1 = *x0 + dx * t1;
    *y1 = *y0 + dy * t1;
    *x0 = ax;
    *y0 = ay;
    return true;
}

typedef struct {
    lv_layer_t *L;
    const view_t *v;
    const uk_map_style_t *st;
    lv_area_t box;            // 地图区，加线宽余量（粗略剔除）
    float ccx, ccy, rr;
} seg_ctx_t;

static void seg(const seg_ctx_t *c, float X0, float Y0, float X1, float Y1, uint32_t color, int w)
{
    float x0, y0, x1, y1;
    to_screen(c->v, X0, Y0, &x0, &y0);
    to_screen(c->v, X1, Y1, &x1, &y1);
    if ((x0 < c->box.x1 && x1 < c->box.x1) || (x0 > c->box.x2 && x1 > c->box.x2) || (y0 < c->box.y1 && y1 < c->box.y1) ||
        (y0 > c->box.y2 && y1 > c->box.y2))
        return;
    if (c->rr > 0 && !clip_circle(&x0, &y0, &x1, &y1, c->ccx, c->ccy, c->rr)) return;
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = lv_color_hex(color);
    d.width = w;
    d.round_start = d.round_end = 1;
    d.p1.x = x0;
    d.p1.y = y0;
    d.p2.x = x1;
    d.p2.y = y1;
    lv_draw_line(c->L, &d);
}

// 一遍：kind 0 走过的，1 没走的描边，2 没走的。k、t 是离车最近的那段和段内位置
static void route_pass(const seg_ctx_t *c, const mn_route_t *rt, int k, float t, int kind, uint32_t color, int w)
{
    int32_t x = rt->x0, y = rt->y0;
    for (int i = 1; i < rt->n; i++) {
        int32_t px = x, py = y;
        motonav_route_step(rt, i, &x, &y);
        int s = i - 1;   // 段号
        float mx = px + (x - px) * t, my = py + (y - py) * t;   // 段 k 上离车最近的点
        if (kind == 0) {
            if (s < k) seg(c, px, py, x, y, color, w);
            else if (s == k) seg(c, px, py, mx, my, color, w);
        } else {
            if (s > k) seg(c, px, py, x, y, color, w);
            else if (s == k) seg(c, mx, my, x, y, color, w);
        }
    }
}

// 离车最近的段 *k 和段内位置 *t（平面坐标里算）。和车头方向相反的段加 15 m 的距离：路线掉头、原路折返时
// 去程和回程叠在一起，按朝向挑车正在走的那一段
static void route_near(const map_t *M, const mn_route_t *rt, const view_t *v, int *kk, float *tt)
{
    int k = 0;
    float bt = 0, bd = 1e30f;
    float hs = v->sn, hc = v->cs;   // 车头方向（东、北分量）
    int32_t x = rt->x0, y = rt->y0;
    for (int i = 1; i < rt->n; i++) {
        int32_t px = x, py = y;
        motonav_route_step(rt, i, &x, &y);
        float dx = x - px, dy = y - py, l2 = dx * dx + dy * dy;
        float t = l2 > 0 ? ((M->cx - px) * dx + (M->cy - py) * dy) / l2 : 0;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        float ex = px + dx * t - M->cx, ey = py + dy * t - M->cy, d = ex * ex + ey * ey;
        if (dx * hs + dy * hc < 0) d += 15.0f * 15.0f;
        if (d < bd) {
            bd = d;
            bt = t;
            k = i - 1;
        }
    }
    *kk = k;
    *tt = bt;
}

static void draw_route(lv_layer_t *L, const lv_area_t *a, const map_t *M, const mn_map_t *mp)
{
    const uk_map_style_t *st = M->st;
    const mn_route_t *rt = &mp->route;
    view_t v = view_of(M, a);
    int k;
    float bt;
    route_near(M, rt, &v, &k, &bt);
    int32_t x = rt->x0, y = rt->y0;
    for (int i = 1; i < rt->n; i++) motonav_route_step(rt, i, &x, &y);   // 终点
    int pad = st->route_w / 2 + st->edge_w + 2;
    seg_ctx_t c = {L, &v, st, {a->x1 - pad, a->y1 - pad, a->x2 + pad, a->y2 + pad}, v.ox + UK_C, v.oy + UK_C,
                   st->clip_r > 0 ? st->clip_r - st->route_w / 2.0f - st->edge_w : 0};
    if (st->show_passed) route_pass(&c, rt, k, bt, 0, st->passed, st->passed_w ? st->passed_w : st->route_w);
    if (st->edge_w) route_pass(&c, rt, k, bt, 1, st->edge, st->route_w + 2 * st->edge_w);
    route_pass(&c, rt, k, bt, 2, st->route, st->route_w);

    if (st->dest && rt->n > 1) {   // 终点：路线色圆点、白边
        float ex, ey;
        to_screen(&v, (float)x, (float)y, &ex, &ey);
        int r = st->route_w + 2;
        bool in = st->clip_r <= 0 || (ex - c.ccx) * (ex - c.ccx) + (ey - c.ccy) * (ey - c.ccy) < (st->clip_r - r) * (st->clip_r - r);
        if (in && ex > a->x1 - r && ex < a->x2 + r && ey > a->y1 - r && ey < a->y2 + r) {
            lv_draw_arc_dsc_t d;
            lv_draw_arc_dsc_init(&d);
            d.center.x = (int32_t)lroundf(ex);
            d.center.y = (int32_t)lroundf(ey);
            d.start_angle = 0;
            d.end_angle = 360;
            d.radius = r + 2;
            d.width = r + 2;
            d.color = lv_color_white();
            lv_draw_arc(L, &d);
            d.radius = r;
            d.width = r;
            d.color = lv_color_hex(st->route);
            lv_draw_arc(L, &d);
        }
    }
}

// ---- 地图叠加（G5、G8、G16，uk_map.h uk_map_ovl_t）----
static seg_ctx_t ovl_ctx(lv_layer_t *L, const lv_area_t *a, const view_t *v, const uk_map_style_t *st, int w)
{
    int pad = w / 2 + 2;
    seg_ctx_t c = {L, v, st, {a->x1 - pad, a->y1 - pad, a->x2 + pad, a->y2 + pad}, v->ox + UK_C, v->oy + UK_C,
                   st->clip_r > 0 ? st->clip_r - w / 2.0f : 0};
    return c;
}

// 原路线：整条淡色细线（在路线下面画）
static void ovl_ghost(lv_layer_t *L, const lv_area_t *a, const map_t *M, const mn_route_t *g, const view_t *v)
{
    const uk_map_ovl_t *o = M->st->ovl;
    seg_ctx_t c = ovl_ctx(L, a, v, M->st, o->ghost_w);
    int32_t x = g->x0, y = g->y0;
    for (int i = 1; i < g->n; i++) {
        int32_t px = x, py = y;
        motonav_route_step(g, i, &x, &y);
        seg(&c, px, py, x, y, o->ghost, o->ghost_w);
    }
}

// 前方路线改色：弯急开着按每段弯急涂；否则只涂 #u 不畅通的那几段（米数从路线起点算）
static void ovl_route(lv_layer_t *L, const lv_area_t *a, const map_t *M, const mn_route_t *rt, const view_t *v, int k, float t)
{
    const uk_map_ovl_t *o = M->st->ovl;
    bool curve = M->curve && rt->curv;
    if (!curve && !M->traf.n) return;
    int w = M->st->route_w;
    seg_ctx_t c = ovl_ctx(L, a, v, M->st, w);
    float cum = 0;
    int32_t x = rt->x0, y = rt->y0;
    for (int i = 1; i < rt->n; i++) {
        int32_t px = x, py = y;
        motonav_route_step(rt, i, &x, &y);
        int s = i - 1;
        float sl = hypotf((float)(x - px), (float)(y - py));
        if (s >= k && sl > 0) {
            float f0 = s == k ? t : 0, dx = (float)(x - px), dy = (float)(y - py);
            if (curve) {
                seg(&c, px + dx * f0, py + dy * f0, x, y, o->curv[motonav_route_seg_curv(rt, s)], w);
            } else {
                for (int j = 0; j < M->traf.n; j++) {
                    float lo = M->traf.seg[j].a - cum, hi = M->traf.seg[j].b - cum;   // 这一段里的米数
                    if (lo < f0 * sl) lo = f0 * sl;
                    if (hi > sl) hi = sl;
                    if (hi <= lo) continue;
                    uint8_t st = M->traf.seg[j].st;
                    uint32_t col = o->traf[st >= 4 ? 2 : st == 3 ? 1 : 0];
                    seg(&c, px + dx * lo / sl, py + dy * lo / sl, px + dx * hi / sl, py + dy * hi / sl, col, w);
                }
            }
        }
        cum += sl;
    }
}

// 点在不在地图看得到的地方（地图区、clip_r 圆、屏幕圆内），留 m 像素边
static bool ovl_in(const lv_area_t *a, const view_t *v, const uk_map_style_t *st, float x, float y, float m)
{
    if (x < a->x1 + m || x > a->x2 - m || y < a->y1 + m || y > a->y2 - m) return false;
    float cx = v->ox + UK_C, cy = v->oy + UK_C, r = (st->clip_r > 0 ? st->clip_r : UK_C) - m;
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) < r * r;
}

// 前方路线上的红绿灯（type 2 路线带的位置）：小灯箱立在路上（底边在灯的位置）
static void ovl_lights(lv_layer_t *L, const lv_area_t *a, const map_t *M, const mn_route_t *rt, const view_t *v, int k, float t)
{
    float h = M->st->ovl->light_h;
    for (int i = 0; i < rt->lights; i++) {
        const uint8_t *q = rt->ld + (size_t)i * 11;
        int32_t X = (int32_t)(q[0] | q[1] << 8 | q[2] << 16 | (uint32_t)q[3] << 24);
        int32_t Y = (int32_t)(q[4] | q[5] << 8 | q[6] << 16 | (uint32_t)q[7] << 24);
        int sg = q[8] | q[9] << 8;
        if (sg < k || (sg == k && q[10] / 255.0f < t)) continue;   // 走过了
        float sx, sy;
        to_screen(v, (float)X, (float)Y, &sx, &sy);
        if (!ovl_in(a, v, M->st, sx, sy - h / 2, h * 0.6f)) continue;
        uk_light_paint(L, sx, sy - h / 2 - 1, h);
    }
}

// 电子眼、安全提示：路上小圆点 + 旁边的图标牌。离车近的先摆；牌子先放右上，挨着别的牌子或车标就放左上，
// 再不行往上叠（每次一个牌子高），都不行只留圆点。牌子和圆点之间一条牵引线
#define OVL_CAR_R 18.0f
static void ovl_cams(lv_layer_t *L, const lv_area_t *a, const map_t *M, const view_t *v)
{
    const uk_map_ovl_t *o = M->st->ovl;
    const uk_map_style_t *st = M->st;
    float h = o->icon, r = h / 2 + 1;
    struct { float sx, sy, d; int i; } c[MN_CAMS_MAX];
    int n = 0;
    for (int i = 0; i < M->cams.n; i++) {
        float sx, sy;
        to_screen(v, (float)M->cams.cam[i].x, (float)M->cams.cam[i].y, &sx, &sy);
        if (!ovl_in(a, v, st, sx, sy, 4)) continue;
        float dx = M->cams.cam[i].x - M->cx, dy = M->cams.cam[i].y - M->cy;
        c[n].sx = sx;
        c[n].sy = sy;
        c[n].d = dx * dx + dy * dy;
        c[n].i = i;
        n++;
    }
    for (int i = 1; i < n; i++)   // 按离车远近排（最多 10 个，插入排序）
        for (int j = i; j > 0 && c[j].d < c[j - 1].d; j--) {
            __typeof__(c[0]) tmp = c[j];
            c[j] = c[j - 1];
            c[j - 1] = tmp;
        }
    float px[MN_CAMS_MAX + 1], py[MN_CAMS_MAX + 1], pr[MN_CAMS_MAX + 1];   // 已经占了的圆：车标 + 摆好的牌子
    int np = 0;
    px[np] = v->ox + st->car_x;
    py[np] = v->oy + st->car_y;
    pr[np++] = OVL_CAR_R;
    float bx[MN_CAMS_MAX], by[MN_CAMS_MAX];
    bool ok[MN_CAMS_MAX];
    float off = h * 0.55f + 4;
    for (int j = 0; j < n; j++) {
        ok[j] = false;
        for (int tries = 0; tries < 8 && !ok[j]; tries++) {
            float x = c[j].sx + ((tries & 1) ? -off : off), y = c[j].sy - off - (tries >> 1) * (h + 3);
            if (!ovl_in(a, v, st, x, y, r)) continue;
            bool free = true;
            for (int q = 0; q < np && free; q++)
                if ((x - px[q]) * (x - px[q]) + (y - py[q]) * (y - py[q]) < (r + pr[q] + 2) * (r + pr[q] + 2)) free = false;
            if (!free) continue;
            ok[j] = true;
            bx[j] = x;
            by[j] = y;
            px[np] = x;
            py[np] = y;
            pr[np++] = r;
        }
    }
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = lv_color_hex(o->pin);
    d.width = 2;
    d.round_start = d.round_end = 1;
    lv_draw_arc_dsc_t ad;
    lv_draw_arc_dsc_init(&ad);
    ad.start_angle = 0;
    ad.end_angle = 360;
    for (int j = 0; j < n; j++) {
        if (ok[j]) {
            d.p1.x = (int32_t)lroundf(c[j].sx);
            d.p1.y = (int32_t)lroundf(c[j].sy);
            d.p2.x = (int32_t)lroundf(bx[j]);
            d.p2.y = (int32_t)lroundf(by[j]);
            lv_draw_line(L, &d);
        }
        ad.center.x = (int32_t)lroundf(c[j].sx);
        ad.center.y = (int32_t)lroundf(c[j].sy);
        ad.radius = ad.width = 5;
        ad.color = lv_color_hex(o->pin);
        lv_draw_arc(L, &ad);
        ad.radius = ad.width = 2;
        ad.color = lv_color_white();
        lv_draw_arc(L, &ad);
    }
    for (int j = 0; j < n; j++)
        if (ok[j]) {
            int i = c[j].i;
            uk_cam_paint(L, bx[j], by[j], h, M->cams.cam[i].icon, M->cams.cam[i].limit, true);
        }
}

// map_draw 里调：base 之后、路线前后各一段
static void draw_ovl_under(lv_layer_t *L, const lv_area_t *a, const map_t *M, const mn_map_t *mp)
{
    if (M->fx || M->clean || M->cruise || !mp->have_ghost || mp->ghost.frame != M->frame) return;
    view_t v = view_of(M, a);
    ovl_ghost(L, a, M, &mp->ghost, &v);
}

// 清爽模式（#w）：叠加一样都不画，只剩底图和路线
static void draw_ovl_over(lv_layer_t *L, const lv_area_t *a, const map_t *M, const mn_map_t *mp)
{
    if (M->clean || M->fx) return;
    view_t v = view_of(M, a);
    bool route = (M->what & UK_MAP_ROUTE) && mp->have_route && mp->route.frame == M->frame && mp->route.n > 1;
    if (route) {
        int k;
        float t;
        route_near(M, &mp->route, &v, &k, &t);
        ovl_route(L, a, M, &mp->route, &v, k, t);
        if (M->st->ovl->light_h) ovl_lights(L, a, M, &mp->route, &v, k, t);
    }
    if (M->cams.n && M->cams.frame == M->frame) ovl_cams(L, a, M, &v);
}

// 每帧底图取样花的时间（实车看）：一帧可能分几块画（同一个 gen），合起来算一帧；每 LOG_FRAMES 帧打一行，
// 写法照 disp.c 的「push N frames, avg X ms」。SPLIT_AB 开着时单核、双核轮流各量一段
#define LOG_FRAMES 60
#ifdef ESP_PLATFORM
static void time_frame(map_t *M)
{
    static int n;
    static int64_t sum, mx;
    if (M->gen == M->t_gen) return;   // 还是同一帧
    if (M->t_cur > 0) {
        n++;
        sum += M->t_cur;
        if (M->t_cur > mx) mx = M->t_cur;
    }
    M->t_gen = M->gen;
    M->t_cur = 0;
    if (n < LOG_FRAMES) return;
    ESP_LOGI("map", "base %d frames, avg %lld.%lld ms, max %lld.%lld ms, %s, %s%s", n, sum / n / 1000, sum / n / 100 % 10,
             mx / 1000, mx / 100 % 10, s_help && s_split ? "2 cores" : "1 core", M->fc ? "fc" : "4col",
             M->st->block > 1 ? ", 3x3" : "");
    n = 0;
    sum = mx = 0;
#if SPLIT_AB
    s_split = !s_split;
#endif
}
#endif

// ---- 像素风标识（A13）：回调 st->mark，表盘按格子直接写层缓冲 ----
typedef struct {
    lv_layer_t *L;
    const map_t *M;
    lv_area_t clip;           // 这一块（地图区 ∩ 层的裁剪区）
    int bpp, ax, ay;          // 每像素字节；格子原点（画布坐标）
} px_priv_t;

void uk_map_px_cell(const uk_map_px_t *p, int c, int r, uint32_t color)
{
    const px_priv_t *P = p->priv;
    const map_t *M = P->M;
    const int B = p->block;
    uint32_t cc = P->bpp == 2 ? lv_color_to_u16(lv_color_hex(rgb(color))) : rgb(color);
    lv_layer_t *L = P->L;
    int x0 = P->ax + c * B, y0 = P->ay + r * B;
    for (int y = y0; y < y0 + B; y++) {
        if (y < P->clip.y1 || y > P->clip.y2) continue;
        int xa = x0 > P->clip.x1 ? x0 : P->clip.x1, xb = x0 + B - 1 < P->clip.x2 ? x0 + B - 1 : P->clip.x2;
        if (M->st->clip_r > 0) {
            int i = y - P->ay;
            if (i < 0 || i >= M->span_h) continue;
            if (M->span_l[i] > xa) xa = M->span_l[i];
            if (M->span_r[i] < xb) xb = M->span_r[i];
        }
        uint8_t *row = L->draw_buf->data + (size_t)L->draw_buf->header.stride * (y - L->buf_area.y1);
        for (int x = xa; x <= xb; x++) put_px(row, x - L->buf_area.x1, P->bpp, cc);
    }
}

static void draw_marks(lv_layer_t *L, const lv_area_t *a, map_t *M, const mn_map_t *mp)
{
    px_priv_t P = {.L = L, .M = M};
    if (!intersect(&P.clip, a, &L->_clip_area)) return;
    P.bpp = layer_bpp(L);
    if (!P.bpp) return;
    flush_layer(L);
    const uk_map_style_t *st = M->st;
    view_t v = view_of(M, a);
    if (st->clip_r > 0) span_build(M, &v, a->y1, lv_area_get_height(a));
    P.ax = a->x1;
    P.ay = a->y1;
    uk_map_px_t p = {.cx = M->cx, .cy = M->cy, .hdg = M->hdg, .block = st->block > 1 ? st->block : 1, .fc = M->fc, .mp = mp};
    p.route = (M->what & UK_MAP_ROUTE) && mp->have_route && mp->route.frame == M->frame && mp->route.n > 1;
    p.c0 = (P.clip.x1 - P.ax) / p.block;
    p.c1 = (P.clip.x2 - P.ax) / p.block;
    p.r0 = (P.clip.y1 - P.ay) / p.block;
    p.r1 = (P.clip.y2 - P.ay) / p.block;
    p.priv = &P;
    st->mark(&p);
}

bool uk_map_pose(lv_obj_t *m, float *x, float *y, float *hdg)
{
    map_t *M = lv_obj_get_user_data(m);
    if (!M || !M->what || M->hdg < 0) return false;
    *x = M->cx;
    *y = M->cy;
    *hdg = M->hdg;
    return true;
}

static void map_draw(lv_event_t *e)
{
    map_t *M = lv_event_get_user_data(e);
    lv_layer_t *L = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    const mn_map_t *mp = ride_map_lock();
#ifdef ESP_PLATFORM
    time_frame(M);
#endif
    if ((M->what & UK_MAP_BASE) && M->fc) draw_base(L, &a, M, mp, true);
    else if ((M->what & UK_MAP_BASE) && mp->have && mp->r.frame == M->frame) draw_base(L, &a, M, mp, false);
    bool ovl = M->st->ovl && !M->st->mark;
    if (ovl) draw_ovl_under(L, &a, M, mp);
    if (M->st->mark) draw_marks(L, &a, M, mp);
    else if (!M->fc && (M->what & UK_MAP_ROUTE) && mp->have_route && mp->route.frame == M->frame && mp->route.n > 1) draw_route(L, &a, M, mp);
    if (ovl) draw_ovl_over(L, &a, M, mp);
    ride_map_unlock();
}

static void map_delete(lv_event_t *e)
{
    free(lv_event_get_user_data(e));   // 不报 G,MS,0（见 tell 上面的说明）
}

lv_obj_t *uk_map(lv_obj_t *p, const uk_map_style_t *st)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(o, st->x, st->y);
    lv_obj_set_size(o, st->w, st->h);
    map_t *M = calloc(1, sizeof(map_t));
    M->st = st;
    M->hdg = -1;
    M->fc_why = 0xFF;
    M->fck = 1;
    M->fc_lut_key = M->fc_lut_bpp = -1;
    M->fo_lut_key = M->fo_lut_bpp = -1;
    M->span_r0 = -1;
    mn_pose_reset(&M->pose);
#ifdef ESP_PLATFORM
    help_init();
#endif
    lv_obj_set_user_data(o, M);
    lv_obj_add_event_cb(o, map_draw, LV_EVENT_DRAW_MAIN, M);
    lv_obj_add_event_cb(o, map_delete, LV_EVENT_DELETE, M);
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    mapfc_sub_map(&s_sub);
    report_style(M);   // 建好就报，app.c 建完表盘时据此判断是不是地图表盘
    return o;
}

void uk_map_set_style(lv_obj_t *m, const uk_map_style_t *st)
{
    map_t *M = lv_obj_get_user_data(m);
    if (!M || M->st == st) return;
    M->st = st;
    M->gen++;
    lv_obj_invalidate(m);
}

int uk_map_update(lv_obj_t *m, const ride_state_t *s)
{
    map_t *M = lv_obj_get_user_data(m);
    int what = 0;
    bool fc = false, cls = false, old_need = false, old_have = false;
    float fck = 1;
    if (M) report_style(M);
    if (M && s->pos_ok) {
        const mn_map_t *mp = ride_map_lock();
        // 全彩帧能用就画它（mapfc_usable：照当前样式（fmt 1）或视角（fmt 2）画的、坐标系对、30 秒内收到、车还在图里），
        // 不能用回退四色底图
        mapfc_why_t why = mapfc_usable(&mp->fc, M->tok, M->gtok, s->pos_frame, s->pos_x, s->pos_y, uk_now_ms);
        // 换了视角（换地图表盘）、新视角的帧还没到：手上那帧 fmt 2 按比例缩放着先画（过渡帧），不退回四色底图
        bool interim = why == MAPFC_STYLE &&
                       mapfc_interim(&mp->fc, M->gtok, s->pos_frame, s->pos_x, s->pos_y, uk_now_ms) == MAPFC_OK;
        fc = why == MAPFC_OK || interim;
        fck = interim ? mapfc_interim_k(&mp->fc.h, M->st->m_px) : 1;
        cls = mapfc_classy(mp->fc.h.fmt);
        old_have = mp->fc_old.have;
        uint8_t key = (uint8_t)(interim ? 0x80 | why : why);
        if (key != M->fc_why) {
#ifdef ESP_PLATFORM
            static const char *const W[] = {"全彩", "没有全彩帧", "全彩帧样式不对", "全彩帧坐标系不对", "全彩帧太旧", "车开出全彩帧"};
            const mapfc_head_t *h = &mp->fc.h;
            mapfc_xf_t xf;
            mapfc_xform(h, s->pos_x, s->pos_y, 0, &xf);
            ESP_LOGI("map", "地图画法：%s%s（帧 %ux%u 锚点 %u,%u 倾角 %u 视角号 %u/表盘 %u；车在帧里 %.0f,%.0f；#p %.1f,%.1f 帧锚点 %.1f,%.1f m）",
                     W[why], interim ? "，先画旧视角的帧（过渡）" : "", h->w, h->h, h->au, h->av, h->tilt, h->tok, M->gtok,
                     mp->fc.have ? xf.cu : 0.0f, mp->fc.have ? xf.cv : 0.0f, s->pos_x, s->pos_y, h->x_dm / 10.0f, h->y_dm / 10.0f);
#endif
            M->fc_why = key;
        }
        if (fc) what |= UK_MAP_BASE;
        if (mp->have && mp->r.frame == s->pos_frame) {
            // 离底图 10 km 以外不画（定点数会溢出，也没意义）
            float mpp = mp->r.mpp_mm / 1000.0f;
            float u = (s->pos_x - mp->r.x0) / mpp, v = (mp->r.y0 - s->pos_y) / mpp;
            float lim = 10000.0f / mpp;
            if (u > -lim && u < mp->r.w + lim && v > -lim && v < mp->r.h + lim) what |= UK_MAP_BASE;
        }
        if (s->nav_active && mp->have_route && mp->route.frame == s->pos_frame && mp->route.n > 1) what |= UK_MAP_ROUTE;
        ride_map_unlock();
    }
    uk_show(m, what != 0);
    if (!M || !what) {
        // 四色底图放掉、要回来（A4）；上一帧放掉（A8）
        if (M && s->pos_ok) ride_map_fc_tick(uk_now_ms, fc, cls, old_have);
        if (M) M->what = 0;
        return 0;
    }
    // 位置平滑（A9）：#p 的原值变了才喂一个新定位，画的是平滑后的位置和朝向。第一个定位原样画（静态画面和以前一样），
    // 连续行驶时按车速、转弯速度往前推，表盘每 100 ms 刷一次（uk_anim_for），地图跟着连续动
    int hdg = ((s->pos_hdg % 360) + 360) % 360;
    if (!M->raw_have || s->pos_frame != M->raw_frame || s->pos_x != M->raw_x || s->pos_y != M->raw_y || hdg != M->raw_hdg) {
        float kmh = s->speed_ms && uk_now_ms - s->speed_ms < 3000 ? s->speed_kmh : 0;   // 车速过期当停着
        mn_pose_fix(&M->pose, uk_now_ms, s->pos_frame, s->pos_x, s->pos_y, (float)hdg, kmh);
        M->raw_have = true;
        M->raw_frame = s->pos_frame;
        M->raw_x = s->pos_x;
        M->raw_y = s->pos_y;
        M->raw_hdg = hdg;
    }
    float px, py, ph;
    mn_pose_get(&M->pose, uk_now_ms, &px, &py, &ph);
    if (mn_pose_moving(&M->pose, uk_now_ms)) uk_anim_for(200);
    // 上一帧（A8）：新帧在这个位置、朝向还没盖满视野，又换上不到 MAPFC_OLD_KEEP_MS，就留着画；否则放掉
    if (fc && old_have && fck == 1) {
        const mn_map_t *mp = ride_map_lock();
        if (mp->fc_old.have && uk_now_ms - mp->fc_old.t_ms < MAPFC_OLD_KEEP_MS) {
            const uk_map_style_t *st = M->st;
            mapfc_xf_t xf;
            mapfc_xform(&mp->fc.h, px, py, ph, &xf);
            int x1 = st->x > 0 ? st->x : 0, y1 = st->y > 0 ? st->y : 0;
            int x2 = st->x + st->w - 1 < UK_W - 1 ? st->x + st->w - 1 : UK_W - 1;
            int y2 = st->y + st->h - 1 < UK_W - 1 ? st->y + st->h - 1 : UK_W - 1;
            old_need = !mapfc_covers(&mp->fc.h, &xf, st->car_x, st->car_y, x1, y1, x2, y2, UK_C, UK_C,
                                     st->clip_r > 0 ? st->clip_r : UK_C);
        }
        ride_map_unlock();
    }
    // 四色底图放掉、要回来（A4）；上一帧用完放掉（A8）
    if (s->pos_ok) ride_map_fc_tick(uk_now_ms, fc, cls, old_have && !old_need);
    // 叠加要的数据（G5、G8、G16）：只有启用叠加的表盘拷，变了也要重画
    bool ovl_changed = false;
    if (M->st->ovl) {
        bool clean = s->map_clean, curve = s->map_curve, cruise = s->cruise, fx = fx_active();
        ovl_changed = clean != M->clean || fx != M->fx || curve != M->curve || cruise != M->cruise || memcmp(&s->cams, &M->cams, sizeof s->cams) ||
                      memcmp(&s->traf, &M->traf, sizeof s->traf);
        M->clean = clean;
        M->fx = fx;
        M->curve = curve;
        M->cruise = cruise;
        M->cams = s->cams;
        M->traf = s->traf;
    }
    if (what != M->what || fc != M->fc || fck != M->fck || old_need != M->fc_old || s->pos_frame != M->frame || px != M->cx || py != M->cy ||
        ph != M->hdg || s->map_seq != M->seq || ovl_changed) {
        M->what = what;
        M->fc = fc;
        M->fck = fck;
        M->fc_old = old_need;
        M->frame = s->pos_frame;
        M->cx = px;
        M->cy = py;
        M->hdg = ph;
        M->seq = s->map_seq;
        M->gen++;
        lv_obj_invalidate(m);
    }
    return what;
}

float uk_map_hdg(lv_obj_t *m, float raw)
{
    map_t *M = lv_obj_get_user_data(m);
    return M && M->what && M->hdg >= 0 ? M->hdg : raw;
}

static void car_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_layer_t *L = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    int r = lv_area_get_width(&a) / 2 - 2;
    float cx = a.x1 + r + 2, cy = a.y1 + r + 2;
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = (int32_t)cx;
    d.center.y = (int32_t)cy;
    d.start_angle = 0;
    d.end_angle = 360;
    d.radius = r + 2;          // 外面一圈淡阴影
    d.width = r + 2;
    d.color = lv_color_black();
    d.opa = LV_OPA_30;
    lv_draw_arc(L, &d);
    d.opa = LV_OPA_COVER;
    d.radius = r;
    d.width = r;
    d.color = lv_color_white();
    lv_draw_arc(L, &d);
    d.radius = r - 3;
    d.width = r - 3;
    d.color = lv_color_hex((uint32_t)(uintptr_t)lv_obj_get_user_data(o));
    lv_draw_arc(L, &d);
    // 箭头：尖朝上，两翼，凹口
    lv_draw_triangle_dsc_t t;
    lv_draw_triangle_dsc_init(&t);
    t.color = lv_color_white();
    float k = r / 15.0f;
    t.p[0] = (lv_point_precise_t){cx, cy - 9 * k};
    t.p[1] = (lv_point_precise_t){cx - 7 * k, cy + 7 * k};
    t.p[2] = (lv_point_precise_t){cx, cy + 3 * k};
    lv_draw_triangle(L, &t);
    t.p[1] = (lv_point_precise_t){cx + 7 * k, cy + 7 * k};
    lv_draw_triangle(L, &t);
}

lv_obj_t *uk_map_car(lv_obj_t *p, int x, int y, int r, uint32_t fill)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, 2 * r + 4, 2 * r + 4);
    lv_obj_set_pos(o, x - r - 2, y - r - 2);
    lv_obj_set_user_data(o, (void *)(uintptr_t)fill);
    lv_obj_add_event_cb(o, car_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    return o;
}

// ---- 抬头元素（G5、G6、G14）：限速牌、超速红圈、巡航标签 ----
typedef struct {
    const uk_map_hud_t *h;
    lv_obj_t *ring, *lim, *tag;
    lv_obj_t *num, *dist;   // 圆头限速牌（h->font）的数字和距离
} hud_t;

static void hud_ring_draw(lv_event_t *e)
{
    hud_t *H = lv_event_get_user_data(e);
    lv_layer_t *L = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = a.x1 + UK_C;
    d.center.y = a.y1 + UK_C;
    d.radius = H->h->ring_r;
    d.width = H->h->ring_w;
    d.start_angle = 0;
    d.end_angle = 360;
    d.color = lv_color_hex(0xE81C20);
    lv_draw_arc(L, &d);
}

#define C_HUD_RED 0xE02020   // 限速牌红圈，同 uk_limit
static void hud_delete(lv_event_t *e) { free(lv_event_get_user_data(e)); }

lv_obj_t *uk_map_hud(lv_obj_t *p, const uk_map_hud_t *h)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, UK_W, UK_W);
    hud_t *H = calloc(1, sizeof *H);
    H->h = h;
    lv_obj_set_user_data(o, H);
    lv_obj_add_event_cb(o, hud_delete, LV_EVENT_DELETE, H);
    H->ring = lv_obj_create(o);
    lv_obj_remove_style_all(H->ring);
    lv_obj_remove_flag(H->ring, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(H->ring, UK_W, UK_W);
    lv_obj_add_event_cb(H->ring, hud_ring_draw, LV_EVENT_DRAW_MAIN, H);
    lv_obj_add_flag(H->ring, LV_OBJ_FLAG_HIDDEN);
    if (h->font) {
        H->lim = lv_obj_create(o);
        lv_obj_remove_style_all(H->lim);
        lv_obj_remove_flag(H->lim, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(H->lim, 100, 90);
        lv_obj_set_pos(H->lim, h->lim_x - 50, h->lim_y - 28);
        uk_dot(H->lim, 28, C_HUD_RED, LV_ALIGN_TOP_MID, 0, 0);
        uk_dot(H->lim, 22, 0xFFFFFF, LV_ALIGN_TOP_MID, 0, 6);
        H->num = uk_label(H->lim, h->font, 0x000000, LV_ALIGN_TOP_MID, 0, 0);
        lv_obj_t *cap = uk_box(H->lim, 64, 24, 12, h->tag_bg, 0, LV_ALIGN_TOP_MID, 0, 62);
        H->dist = uk_label(cap, &font_mb_20, h->tag_fg, LV_ALIGN_CENTER, 0, 0);
        lv_obj_add_flag(H->lim, LV_OBJ_FLAG_HIDDEN);
    } else {
        H->lim = uk_limit(o, h->lim_x, h->lim_y);
    }
    H->tag = uk_box(o, 112, 34, 17, h->tag_bg, 0, LV_ALIGN_TOP_MID, 0, h->tag_y - 17);
    uk_label(H->tag, &font_cn_24, h->tag_fg, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(H->tag, LV_OBJ_FLAG_HIDDEN);
    return o;
}

void uk_map_hud_set(lv_obj_t *o, const ride_state_t *s)
{
    hud_t *H = lv_obj_get_user_data(o);
    if (fx_active()) {   // 特效期间全藏，不和特效的字叠在一起
        uk_show(H->ring, false);
        uk_show(H->lim, false);
        uk_show(H->tag, false);
        return;
    }
    bool on = s->phone_connected && (s->nav_active || s->cruise) && !s->map_clean;
    bool over = on && uk_over_speed(s);
    uk_show(H->ring, over);
    if (!on || !H->num) {
        if (on) uk_limit_set(H->lim, s, over);
        else uk_show(H->lim, false);
    } else {
        uk_show(H->lim, s->cam_limit > 0);
        if (s->cam_limit > 0) {
            const lv_font_t *f = s->cam_limit >= 100 ? &font_mb_20 : H->h->font;
            if (lv_obj_get_style_text_font(H->num, 0) != f) lv_obj_set_style_text_font(H->num, f, 0);
            lv_obj_align(H->num, LV_ALIGN_TOP_MID, 0, 28 - f->line_height / 2);
            uk_text(H->num, "%d", s->cam_limit);
            char num[12];
            const char *unit;
            uk_dist(s->cam_limit_dist_m, num, sizeof num, &unit);
            uk_text(H->dist, "%s%s", num, unit);
            lv_obj_t *cap = lv_obj_get_parent(H->dist);
            uk_show(cap, s->cam_limit_dist_m >= 0);
            uk_bg(cap, over ? C_HUD_RED : H->h->tag_bg);
            lv_obj_update_layout(H->dist);
            lv_obj_set_width(cap, LV_MAX(48, lv_obj_get_width(H->dist) + 16));
        }
    }
    // 胶囊：巡航「巡航」；导航中高德建议换路（#h，最多 30 秒）「更快路线 省 N 分钟」，绿底。清爽模式也显示，这是要骑手决定的事
    bool fast = s->phone_connected && s->nav_active && s->faster_ms && uk_now_ms - s->faster_ms < 30000;
    lv_obj_t *t = lv_obj_get_child(H->tag, 0);
    if (fast) {
        uk_anim_for(1000);   // 到时自动收起
        uk_text(t, "更快路线 省 %d 分钟", LV_MAX(1, s->faster_min));
        uk_bg(H->tag, 0x1E9E4A);
        uk_color(t, 0xFFFFFF);
    } else {
        uk_text(t, "巡航");
        uk_bg(H->tag, H->h->tag_bg);
        uk_color(t, H->h->tag_fg);
    }
    lv_obj_update_layout(t);
    lv_obj_set_width(H->tag, lv_obj_get_width(t) + 28);
    lv_obj_align(H->tag, LV_ALIGN_TOP_MID, 0, H->h->tag_y - 17);
    uk_show(H->tag, fast || (s->phone_connected && s->cruise));
}

