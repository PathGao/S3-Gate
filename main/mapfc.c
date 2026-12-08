// 'M' type 5 全彩地图帧，说明见 mapfc.h。
#include "mapfc.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "miniz.h"   // ROM 里的 tinfl
#include "esp_heap_caps.h"
#else
#include <zlib.h>
#endif

static uint16_t rd16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | (uint32_t)rd16(p + 2) << 16; }

bool mapfc_head(const uint8_t *p, size_t n, mapfc_head_t *h)
{
    if (n < MAPFC_HDR_MIN) return false;
    size_t hl = p[0];
    if (hl < MAPFC_HDR_MIN || hl > n) return false;
    h->fmt = p[1];
    h->tok = rd16(p + 2);
    h->frame = rd16(p + 4);
    h->x_dm = (int32_t)rd32(p + 6);
    h->y_dm = (int32_t)rd32(p + 10);
    h->lat_e7 = (int32_t)rd32(p + 14);
    h->lon_e7 = (int32_t)rd32(p + 18);
    h->brg_x10 = rd16(p + 22);
    h->mmx = rd16(p + 24);
    h->mmy = rd16(p + 26);
    h->zoom_x100 = rd16(p + 28);
    h->tilt = p[30];
    h->flags = p[31];
    h->w = rd16(p + 32);
    h->h = rd16(p + 34);
    h->au = rd16(p + 36);
    h->av = rd16(p + 38);
    h->ncol = rd16(p + 40);
    // p[42..43] 保留
    bool cls = h->fmt == MAPFC_FMT_CLS4_DEFLATE;
    if ((h->fmt != MAPFC_FMT_IDX8_DEFLATE && !cls && h->fmt != MAPFC_FMT_MIX8_DEFLATE) || !h->tok || !h->w || !h->h || h->w > MAPFC_MAX_SIDE || h->h > MAPFC_MAX_SIDE ||
        (uint32_t)h->w * h->h > MAPFC_MAX_PX || h->au >= h->w || h->av >= h->h || !h->ncol || h->ncol > (cls ? 16 : 256) ||
        !h->mmx || !h->mmy || h->brg_x10 >= 3600)
        return false;
    size_t pl = cls ? 0 : (size_t)h->ncol * 2;   // fmt 2 不带调色板；fmt 1 调色板、fmt 3 混色表每条 2 字节
    if (n - hl < pl + 2) return false;   // 至少要有调色板和两字节压缩流
    h->pal = cls ? NULL : p + hl;
    h->z = p + hl + pl;
    h->zn = n - hl - pl;
    return true;
}

// 解出来的一段（从整份的第 off 字节起 n 个）下标都小于 ncol。fmt 2 一字节两个下标；像素数是奇数时最后一字节的高 4 位是填充，不查
static bool idx_ok(const mapfc_head_t *h, size_t off, const uint8_t *d, size_t n)
{
    if (h->fmt != MAPFC_FMT_CLS4_DEFLATE) {
        if (h->ncol >= 256) return true;
        for (size_t i = 0; i < n; i++)
            if (d[i] >= h->ncol) return false;
        return true;
    }
    if (h->ncol >= 16) return true;
    size_t px = (size_t)h->w * h->h;
    for (size_t i = 0; i < n; i++) {
        if ((d[i] & 15) >= h->ncol) return false;
        if (2 * (off + i) + 1 < px && (d[i] >> 4) >= h->ncol) return false;
    }
    return true;
}

// 解出来的字节按顺序交给 put：off 是这一段在整份里的位置（字节），段不跨 32 KB 环形缓冲的边
typedef void (*put_fn)(void *ctx, size_t off, const uint8_t *p, size_t n);

#ifdef ESP_PLATFORM
// tinfl：dst 不为 NULL 时直接解进 dst（不回绕）；否则输出进 32 KB 环形缓冲（不占整张图），每段交给 put（可以为 NULL，只校验）
static bool inflate_run(const mapfc_head_t *h, uint8_t *dst, put_fn put, void *ctx)
{
    const size_t need = mapfc_bytes(h);
    tinfl_decompressor *r = heap_caps_malloc(sizeof *r, MALLOC_CAP_SPIRAM);
    uint8_t *ring = dst ? NULL : heap_caps_malloc(TINFL_LZ_DICT_SIZE, MALLOC_CAP_SPIRAM);
    bool ok = false;
    if (!r || (!dst && !ring)) goto out;
    tinfl_init(r);
    const uint8_t *in = h->z;
    size_t in_left = h->zn, got = 0, pos = 0;
    for (;;) {
        size_t in_n = in_left, out_n;
        uint8_t *base = dst ? dst : ring, *next = dst ? dst + got : ring + pos;
        out_n = dst ? need - got : TINFL_LZ_DICT_SIZE - pos;
        tinfl_status st = tinfl_decompress(r, in, &in_n, base, next, &out_n,
                                           dst ? TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF : 0);
        in += in_n;
        in_left -= in_n;
        if (out_n > need - got) goto out;   // 比 w×h 多
        if (!idx_ok(h, got, next, out_n)) goto out;
        if (put && out_n) put(ctx, got, next, out_n);
        got += out_n;
        pos = (pos + out_n) & (TINFL_LZ_DICT_SIZE - 1);
        if (st == TINFL_STATUS_DONE) break;
        if (st < 0 || (st == TINFL_STATUS_NEEDS_MORE_INPUT && !in_left)) goto out;
        if (st == TINFL_STATUS_HAS_MORE_OUTPUT && dst && got == need) goto out;   // 解满了还有
    }
    ok = got == need && in_left == 0;
out:
    heap_caps_free(ring);
    heap_caps_free(r);
    return ok;
}
#else
// zlib：dst 不为 NULL 时一次解进 dst；否则分段解进 32 KB 的临时缓冲，每段交给 put（可以为 NULL，只校验）
static bool inflate_run(const mapfc_head_t *h, uint8_t *dst, put_fn put, void *ctx)
{
    const size_t need = mapfc_bytes(h);
    z_stream s = {0};
    if (inflateInit2(&s, -15) != Z_OK) return false;
    s.next_in = (Bytef *)h->z;
    s.avail_in = (uInt)h->zn;
    bool ok = false;
    if (dst) {
        s.next_out = dst;
        s.avail_out = (uInt)need;
        int st = inflate(&s, Z_FINISH);
        ok = st == Z_STREAM_END && s.total_out == need && s.avail_in == 0 && idx_ok(h, 0, dst, need);
    } else {
        static uint8_t tmp[32768];
        size_t got = 0;
        for (;;) {
            s.next_out = tmp;
            s.avail_out = sizeof tmp;
            int st = inflate(&s, Z_NO_FLUSH);
            size_t n = sizeof tmp - s.avail_out;
            if (n > need - got || !idx_ok(h, got, tmp, n)) break;   // 比该有的多、下标越界
            if (put && n) put(ctx, got, tmp, n);
            got += n;
            if (st == Z_STREAM_END) {
                ok = got == need && s.avail_in == 0;
                break;
            }
            if (st != Z_OK) break;   // 流坏了，或者输入用完了还没结束（Z_BUF_ERROR）
        }
    }
    inflateEnd(&s);
    return ok;
}
#endif

bool mapfc_inflate(const mapfc_head_t *h, uint8_t *dst) { return inflate_run(h, dst, NULL, NULL); }

// 按行顺序来的一段下标拷进分块布局：每行按块边切开，一次拷一块里的一截
typedef struct {
    uint8_t *px;
    int w, h;
} tiler_t;

static void tile_put(void *ctx, size_t off, const uint8_t *p, size_t n)
{
    const tiler_t *T = ctx;
    int u = (int)(off % T->w), v = (int)(off / T->w);
    while (n) {
        size_t k = (size_t)(MAPFC_TILE - (u & (MAPFC_TILE - 1)));
        if (k > (size_t)(T->w - u)) k = (size_t)(T->w - u);
        if (k > n) k = n;
        memcpy(T->px + mapfc_tile_off(T->w, T->h, u, v), p, k);
        p += k;
        n -= k;
        u += (int)k;
        if (u == T->w) {
            u = 0;
            v++;
        }
    }
}

bool mapfc_store(mapfc_t *f, const mapfc_head_t *h, int64_t now_ms, void *(*alloc)(size_t), void (*fr)(void *))
{
    size_t need = mapfc_bytes(h);
    f->have = false;
    if (need > f->cap) {
        if (f->px) fr(f->px);
        f->px = alloc(need);
        f->cap = f->px ? need : 0;
        if (!f->px) return false;
    }
    if (mapfc_classy(h->fmt)) {
        // 手机已经按分块顺序排好：直接解进 px，不要环形缓冲
        if (!inflate_run(h, f->px, NULL, NULL)) return false;
        memset(f->pal, 0, sizeof f->pal);
        if (h->fmt == MAPFC_FMT_MIX8_DEFLATE)
            for (int i = 0; i < h->ncol; i++) f->pal[i] = rd16(h->pal + 2 * i);
    } else {
        // 解码要分段（环形缓冲）才能按块重排：多占 32 KB 临时内存，和校验那一遍一样；常驻内存不变（正好 w×h）
        tiler_t T = {f->px, h->w, h->h};
        if (!inflate_run(h, NULL, tile_put, &T)) return false;
        for (int i = 0; i < h->ncol; i++) f->pal[i] = rd16(h->pal + 2 * i);
        for (int i = h->ncol; i < 256; i++) f->pal[i] = 0;
    }
    f->h = *h;
    f->h.pal = NULL;
    f->h.z = NULL;
    f->h.zn = 0;
    f->t_ms = now_ms;
    f->have = true;
    f->seq++;
    return true;
}

void mapfc_free(mapfc_t *f, void (*fr)(void *))
{
    if (f->px) fr(f->px);
    memset(f, 0, sizeof *f);
}

void mapfc_xform(const mapfc_head_t *h, float x, float y, float hdg, mapfc_xf_t *o) { mapfc_xform_k(h, x, y, hdg, 1, o); }

void mapfc_xform_k(const mapfc_head_t *h, float x, float y, float hdg, float k, mapfc_xf_t *o)
{
    const float D = 3.14159265f / 180.0f;
    float b = h->brg_x10 / 10.0f * D, d = hdg * D - b;
    // 车相对锚点（米，东、北）→ 帧的右、前 → 图片像素
    float dE = x - h->x_dm / 10.0f, dN = y - h->y_dm / 10.0f;
    float r = dE * cosf(b) - dN * sinf(b), fw = dE * sinf(b) + dN * cosf(b);
    o->cu = h->au + r * 1000.0f / h->mmx;
    o->cv = h->av - fw * 1000.0f / h->mmy;
    o->cs = k * cosf(d);
    o->sn = k * sinf(d);
}

mapfc_why_t mapfc_interim(const mapfc_t *f, uint16_t gtok, int pos_frame, float x, float y, int64_t now_ms)
{
    if (!f->have || !mapfc_classy(f->h.fmt) || f->h.tok == gtok) return MAPFC_STYLE;
    return mapfc_usable(f, f->h.tok, f->h.tok, pos_frame, x, y, now_ms);
}

float mapfc_interim_k(const mapfc_head_t *h, float m_px)
{
    if (!h->mmx || m_px <= 0) return 1;
    return m_px * 1000.0f / h->mmx;
}

mapfc_why_t mapfc_usable(const mapfc_t *f, uint16_t tok, uint16_t gtok, int pos_frame, float x, float y, int64_t now_ms)
{
    if (!f->have) return MAPFC_NONE;
    if (f->h.tok != (mapfc_classy(f->h.fmt) ? gtok : tok)) return MAPFC_STYLE;
    if (f->h.frame != pos_frame) return MAPFC_FRAME;
    if (now_ms - f->t_ms > MAPFC_MAX_AGE_MS) return MAPFC_OLD;
    mapfc_xf_t xf;
    mapfc_xform(&f->h, x, y, 0, &xf);
    if (!(xf.cu >= 0 && xf.cu < f->h.w && xf.cv >= 0 && xf.cv < f->h.h)) return MAPFC_AWAY;
    return MAPFC_OK;
}

void mapfc_push(mapfc_t *cur, mapfc_t *old, mapfc_t *fresh, void (*fr)(void *))
{
    if (old->px) fr(old->px);
    memset(old, 0, sizeof *old);
    bool keep = cur->have && mapfc_classy(cur->h.fmt) && mapfc_classy(fresh->h.fmt) &&
                cur->h.tok == fresh->h.tok && cur->h.frame == fresh->h.frame;
    if (keep) {
        *old = *cur;
        old->t_ms = fresh->t_ms;   // 降为旧帧的时刻（MAPFC_OLD_KEEP_MS 从这里算）
    } else if (cur->px) {
        fr(cur->px);
    }
    *cur = *fresh;
    memset(fresh, 0, sizeof *fresh);
}

// 屏幕点 (sx, sy) 落在帧里（留半个像素，双线性要右边、下边那一个）
static bool in_frame(const mapfc_head_t *h, const mapfc_xf_t *xf, float car_x, float car_y, float sx, float sy)
{
    float dx = sx - car_x, dy = sy - car_y;
    float u = xf->cu + dx * xf->cs - dy * xf->sn, v = xf->cv + dx * xf->sn + dy * xf->cs;
    return u >= 0.5f && u <= h->w - 1.5f && v >= 0.5f && v <= h->h - 1.5f;
}

bool mapfc_covers(const mapfc_head_t *h, const mapfc_xf_t *xf, float car_x, float car_y, int x1, int y1, int x2, int y2,
                  float ccx, float ccy, float r)
{
    // 区域 = 矩形 ∩ 圆，是凸的；帧在屏幕上也是凸的（转过的矩形），所以边界上的点都在帧里，整个区域就在帧里。
    // 边界由矩形的边（在圆里那几段）和圆弧（在矩形里那几段）组成，两样都密密地取点（隔 4 像素左右）
    float ax = x1 + 0.5f, ay = y1 + 0.5f, bx = x2 + 0.5f, by = y2 + 0.5f;   // 像素中心
    float r2 = r * r;
    const int N = 64;
    for (int e = 0; e < 4; e++)
        for (int i = 0; i <= N; i++) {
            float t = (float)i / N, sx, sy;
            if (e == 0) sx = ax + (bx - ax) * t, sy = ay;
            else if (e == 1) sx = ax + (bx - ax) * t, sy = by;
            else if (e == 2) sx = ax, sy = ay + (by - ay) * t;
            else sx = bx, sy = ay + (by - ay) * t;
            if (r > 0 && (sx - ccx) * (sx - ccx) + (sy - ccy) * (sy - ccy) > r2) continue;
            if (!in_frame(h, xf, car_x, car_y, sx, sy)) return false;
        }
    if (r > 0)
        for (int i = 0; i < 4 * N; i++) {
            float a = 6.2831853f * i / (4 * N), sx = ccx + (r - 0.5f) * cosf(a), sy = ccy + (r - 0.5f) * sinf(a);
            if (sx < ax || sx > bx || sy < ay || sy > by) continue;
            if (!in_frame(h, xf, car_x, car_y, sx, sy)) return false;
        }
    return true;
}

int mapfc_hold_step(mapfc_hold_t *s, bool fc_ok, bool cls, bool have4, int64_t now_ms)
{
    if (fc_ok) {
        if (!s->ok_since) s->ok_since = now_ms ? now_ms : 1;
        s->asked_ms = 0;
        if (cls && have4 && !s->released && now_ms - s->ok_since >= MAPFC_RELEASE_MS) {
            s->released = true;
            return MAPFC_HOLD_RELEASE;
        }
        return MAPFC_HOLD_NONE;
    }
    s->ok_since = 0;
    if (!s->released) return MAPFC_HOLD_NONE;
    if (s->asked_ms && now_ms - s->asked_ms < MAPFC_ASK_EVERY_MS) return MAPFC_HOLD_NONE;
    s->asked_ms = now_ms ? now_ms : 1;
    return MAPFC_HOLD_ASK;
}

uint32_t mapfc_mix(uint32_t a, uint32_t b, uint32_t t)
{
    uint32_t o = 0;
    for (int s = 0; s <= 16; s += 8) {
        uint32_t x = a >> s & 0xFF, y = b >> s & 0xFF;
        o |= ((x * (256 - t) + y * t + 128) >> 8) << s;
    }
    return o;
}

void mapfc_mix_pal(const uint32_t cls[MAPFC_NCLS], const uint16_t *mix, int n, uint32_t *out)
{
    for (int i = 0; i < n; i++) out[i] = mapfc_mix(cls[mix[i] & 15], cls[mix[i] >> 4 & 15], mix[i] >> 8);
}

uint16_t mapfc_to565(uint32_t c)
{
    uint32_t r = ((c >> 16 & 0xFF) * 31 + 127) / 255, g = ((c >> 8 & 0xFF) * 63 + 127) / 255, b = ((c & 0xFF) * 31 + 127) / 255;
    return (uint16_t)(r << 11 | g << 5 | b);
}

void mapfc_cls_pal(const uint32_t col[4], uint32_t route, uint32_t edge, uint32_t passed, uint32_t roof, uint32_t side,
                   uint32_t out[MAPFC_NCLS])
{
    uint32_t g = col[0] & 0xFFFFFF, road = col[1] & 0xFFFFFF;
    roof = roof ? roof & 0xFFFFFF : g;
    side = side ? side & 0xFFFFFF : g;
    out[MAPFC_C_GROUND] = g;
    out[MAPFC_C_ROAD_MINOR] = out[MAPFC_C_ROAD] = out[MAPFC_C_ROAD_MAIN] = road;
    out[MAPFC_C_ROAD_EDGE] = mapfc_mix(g, road, 128);
    out[MAPFC_C_GREEN] = col[2] & 0xFFFFFF;
    out[MAPFC_C_WATER] = col[3] & 0xFFFFFF;
    out[MAPFC_C_ROOF] = out[MAPFC_C_ROOF_SP] = roof;
    out[MAPFC_C_SIDE_LIT] = mapfc_mix(g, side, 128);
    out[MAPFC_C_SIDE_MID] = mapfc_mix(g, side, 192);
    out[MAPFC_C_SIDE_DARK] = side;
    out[MAPFC_C_BLD_EDGE] = mapfc_mix(g, side, 96);
    out[MAPFC_C_ROUTE] = route & 0xFFFFFF;
    out[MAPFC_C_ROUTE_EDGE] = edge & 0xFFFFFF;
    out[MAPFC_C_PASSED] = passed & 0xFFFFFF;
}

void mapfc_sub_init(mapfc_sub_t *s)
{
    memset(s, 0, sizeof *s);
    strcpy(s->told, "G,MS,0");
}

void mapfc_sub_begin(mapfc_sub_t *s) { s->maps = 0; }

const char *mapfc_sub_style(mapfc_sub_t *s, const char *line)
{
    if (strcmp(line, s->told) == 0) return NULL;
    snprintf(s->told, sizeof s->told, "%s", line);
    return s->told;
}

const char *mapfc_sub_end(mapfc_sub_t *s, const char *stop) { return s->maps ? NULL : mapfc_sub_style(s, stop); }
