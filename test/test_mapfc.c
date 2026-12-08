// 主机上跑：cc -I main test/test_mapfc.c main/mapfc.c -lz -lm -o /tmp/test_mapfc && /tmp/test_mapfc
// 'M' type 5 全彩帧：头、解压校验、能不能用（回退四色的条件）、屏幕到图片的换算；fmt 2（4 位类别）的往返、类别调色板、
// 新旧两帧（A8）、四色底图放掉和要回来（A4）
#include "check.h"
#include "mapfc.h"
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static void put16(uint8_t *p, int v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; }
static void put32(uint8_t *p, int32_t v) { for (int i = 0; i < 4; i++) p[i] = ((uint32_t)v >> (8 * i)) & 0xFF; }

static size_t deflate_raw(const uint8_t *in, size_t n, uint8_t *out, size_t cap)
{
    z_stream s = {0};
    deflateInit2(&s, 9, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY);
    s.next_in = (Bytef *)in;
    s.avail_in = (uInt)n;
    s.next_out = out;
    s.avail_out = (uInt)cap;
    deflate(&s, Z_FINISH);
    size_t r = s.total_out;
    deflateEnd(&s);
    return r;
}

// 一帧：w×h，锚点 (au, av)，坐标系 7，锚点 (100.0 m, 200.0 m)，朝向 brg°，每像素 1000 mm（纵向 mmy），ncol 色，
// 下标按 idx(x, y)。hl 是头长（> 44 模拟以后加了字段）
static size_t frame(uint8_t *p, int hl, int w, int h, int au, int av, int brg, int mmy, int ncol, int maxidx)
{
    memset(p, 0, hl);
    p[0] = (uint8_t)hl;
    p[1] = MAPFC_FMT_IDX8_DEFLATE;
    put16(p + 2, 0x1234);
    put16(p + 4, 7);
    put32(p + 6, 1000);
    put32(p + 10, 2000);
    put32(p + 14, 302500000);
    put32(p + 18, 1201500000);
    put16(p + 22, brg * 10);
    put16(p + 24, 1000);
    put16(p + 26, mmy);
    put16(p + 28, 1700);
    p[30] = 0;
    p[31] = 1;
    put16(p + 32, w);
    put16(p + 34, h);
    put16(p + 36, au);
    put16(p + 38, av);
    put16(p + 40, ncol);
    size_t n = hl;
    for (int i = 0; i < ncol; i++, n += 2) put16(p + n, 0x1000 + i);
    uint8_t *px = malloc((size_t)w * h);
    for (int i = 0; i < w * h; i++) px[i] = (uint8_t)(i % (maxidx + 1));
    n += deflate_raw(px, (size_t)w * h, p + n, 1 << 20);
    free(px);
    return n;
}

static uint8_t buf[1 << 20];

static void test_head_inflate(void)
{
    mapfc_head_t h;
    size_t n = frame(buf, 44, 40, 30, 20, 20, 0, 1000, 4, 3);
    CHECK(mapfc_head(buf, n, &h));
    CHECK_EQ(h.tok, 0x1234);
    CHECK_EQ(h.frame, 7);
    CHECK_EQ(h.w, 40);
    CHECK_EQ(h.ncol, 4);
    CHECK_EQ(h.lat_e7, 302500000);
    CHECK(mapfc_inflate(&h, NULL));
    uint8_t *d = malloc(40 * 30);
    CHECK(mapfc_inflate(&h, d));
    CHECK_EQ(d[5], 1);
    CHECK_EQ(d[7], 3);
    free(d);

    // 头变长（以后加字段）：多的跳过
    n = frame(buf, 52, 40, 30, 20, 20, 0, 1000, 4, 3);
    CHECK(mapfc_head(buf, n, &h) && mapfc_inflate(&h, NULL));

    // 下标超出调色板
    n = frame(buf, 44, 40, 30, 20, 20, 0, 1000, 3, 3);
    CHECK(mapfc_head(buf, n, &h));
    CHECK(!mapfc_inflate(&h, NULL));

    // 流截断、后面多出数据
    n = frame(buf, 44, 40, 30, 20, 20, 0, 1000, 4, 3);
    CHECK(mapfc_head(buf, n - 3, &h) && !mapfc_inflate(&h, NULL));
    buf[n] = 0x55;
    CHECK(mapfc_head(buf, n + 1, &h) && !mapfc_inflate(&h, NULL));

    // 解出来的像素数和 w×h 对不上（头里谎报高度）
    n = frame(buf, 44, 40, 30, 20, 20, 0, 1000, 4, 3);
    put16(buf + 34, 31);
    CHECK(mapfc_head(buf, n, &h) && !mapfc_inflate(&h, NULL));

    // 头不认：格式、尺寸超限、锚点出图、样式号 0、长度不够
    n = frame(buf, 44, 40, 30, 20, 20, 0, 1000, 4, 3);
    buf[1] = 4;
    CHECK(!mapfc_head(buf, n, &h));
    buf[1] = 1;
    put16(buf + 32, 641);
    CHECK(!mapfc_head(buf, n, &h));
    put16(buf + 32, 640);
    put16(buf + 34, 640);
    CHECK(!mapfc_head(buf, n, &h));   // 640×640 超过 MAPFC_MAX_PX
    put16(buf + 32, 40);
    put16(buf + 34, 30);
    put16(buf + 36, 40);
    CHECK(!mapfc_head(buf, n, &h));
    put16(buf + 36, 20);
    put16(buf + 2, 0);
    CHECK(!mapfc_head(buf, n, &h));
    put16(buf + 2, 0x1234);
    CHECK(mapfc_head(buf, n, &h));
    CHECK(!mapfc_head(buf, 43, &h));
    buf[0] = 40;
    CHECK(!mapfc_head(buf, n, &h));
}

static void *a(size_t n) { return malloc(n); }

static void test_usable(void)
{
    mapfc_t f = {0};
    mapfc_head_t h;
    CHECK_EQ(mapfc_usable(&f, 0x1234, 0x5555, 7, 100, 200, 0), MAPFC_NONE);
    size_t n = frame(buf, 44, 40, 30, 20, 20, 0, 1000, 4, 3);
    CHECK(mapfc_head(buf, n, &h));
    CHECK(mapfc_store(&f, &h, 1000, a, free));
    CHECK(f.have && f.seq == 1 && f.pal[2] == 0x1002 && f.pal[4] == 0);
    CHECK_EQ(mapfc_usable(&f, 0x1234, 0x5555, 7, 100, 200, 1000), MAPFC_OK);
    CHECK_EQ(mapfc_usable(&f, 0x9999, 0x5555, 7, 100, 200, 1000), MAPFC_STYLE);   // 换了表盘或配色
    CHECK_EQ(mapfc_usable(&f, 0x1234, 0x5555, 8, 100, 200, 1000), MAPFC_FRAME);
    CHECK_EQ(mapfc_usable(&f, 0x1234, 0x5555, 7, 100, 200, 1000 + MAPFC_MAX_AGE_MS), MAPFC_OK);
    CHECK_EQ(mapfc_usable(&f, 0x1234, 0x5555, 7, 100, 200, 1001 + MAPFC_MAX_AGE_MS), MAPFC_OLD);
    // 往北开 19 m 还在图里（锚点上面 20 像素），21 m 出图
    CHECK_EQ(mapfc_usable(&f, 0x1234, 0x5555, 7, 100, 219, 1000), MAPFC_OK);
    CHECK_EQ(mapfc_usable(&f, 0x1234, 0x5555, 7, 100, 221, 1000), MAPFC_AWAY);
    CHECK_EQ(mapfc_usable(&f, 0x1234, 0x5555, 7, 79, 200, 1000), MAPFC_AWAY);

    // 换一张同样大的：原地解，不重新申请
    uint8_t *old = f.px;
    CHECK(mapfc_store(&f, &h, 2000, a, free) && f.px == old && f.seq == 2);
    // 坏帧：have 清掉（回退四色）
    n = frame(buf, 44, 40, 30, 20, 20, 0, 1000, 3, 3);
    CHECK(mapfc_head(buf, n, &h));
    CHECK(!mapfc_store(&f, &h, 3000, a, free) && !f.have);
    CHECK_EQ(mapfc_usable(&f, 0x1234, 0x5555, 7, 100, 200, 3000), MAPFC_NONE);
    mapfc_free(&f, free);
}

// 分块存（A3）：store 后每个 (u, v) 按 mapfc_tile_off 取到的下标和按行解出来的一样；布局正好 w×h 字节、
// 每个位置只用一次。尺寸取除不尽 16 的（最右一块窄、最下一条带矮），大图跨过 32 KB 的分段
static void test_tiles(void)
{
    static const int WH[][2] = {{40, 30}, {16, 16}, {17, 1}, {1, 33}, {530, 530}, {640, 512}};
    for (size_t k = 0; k < sizeof WH / sizeof WH[0]; k++) {
        int w = WH[k][0], h = WH[k][1];
        size_t n = frame(buf, 44, w, h, 0, 0, 0, 1000, 256, 250);
        mapfc_head_t hd;
        CHECK(mapfc_head(buf, n, &hd));
        uint8_t *lin = malloc((size_t)w * h), *seen = calloc((size_t)w * h, 1);
        CHECK(mapfc_inflate(&hd, lin));
        mapfc_t f = {0};
        CHECK(mapfc_store(&f, &hd, 0, a, free));
        int bad = 0;
        for (int v = 0; v < h; v++)
            for (int u = 0; u < w; u++) {
                size_t o = mapfc_tile_off(w, h, u, v);
                if (o >= (size_t)w * h || seen[o]++ || f.px[o] != lin[(size_t)v * w + u]) bad++;
            }
        CHECK_EQ(bad, 0);
        mapfc_free(&f, free);
        free(lin);
        free(seen);
    }
}

static void test_xform(void)
{
    mapfc_head_t h;
    size_t n = frame(buf, 44, 400, 400, 200, 250, 0, 2000, 4, 3);
    CHECK(mapfc_head(buf, n, &h));
    mapfc_xf_t x;
    // 车就在锚点、朝向同帧：一比一
    mapfc_xform(&h, 100, 200, 0, &x);
    CHECK_NEAR(x.cu, 200, 1e-3);
    CHECK_NEAR(x.cv, 250, 1e-3);
    CHECK_NEAR(x.cs, 1, 1e-6);
    CHECK_NEAR(x.sn, 0, 1e-6);
    // 往东 5 m、往北 10 m：横向 1000 mm/px → 右 5 像素；纵向 2000 mm/px → 上 5 像素
    mapfc_xform(&h, 105, 210, 0, &x);
    CHECK_NEAR(x.cu, 205, 1e-3);
    CHECK_NEAR(x.cv, 245, 1e-3);
    // 车头转向正东（帧是正北朝上）：屏幕上车前方 100 像素是图片里车右边 100 像素
    mapfc_xform(&h, 100, 200, 90, &x);
    float dx = 0, dy = -100;
    CHECK_NEAR(x.cu + dx * x.cs - dy * x.sn, 300, 1e-3);
    CHECK_NEAR(x.cv + dx * x.sn + dy * x.cs, 250, 1e-3);
    // 帧本身朝东（方位 90）：车往东走 10 m 是图片上往上 5 像素（纵向 2 m/px）
    n = frame(buf, 44, 400, 400, 200, 250, 90, 2000, 4, 3);
    CHECK(mapfc_head(buf, n, &h));
    mapfc_xform(&h, 110, 200, 90, &x);
    CHECK_NEAR(x.cu, 200, 1e-3);
    CHECK_NEAR(x.cv, 245, 1e-3);
}

// ---- fmt 2：4 位类别 ----
// 按分块顺序排、两个像素一字节（低 4 位在前），同手机 FullColor.pack4
static size_t pack4(const uint8_t *cls, int w, int h, uint8_t *out)
{
    size_t nb = ((size_t)w * h + 1) / 2;
    memset(out, 0, nb);
    for (int v = 0; v < h; v++)
        for (int u = 0; u < w; u++) {
            size_t o = mapfc_tile_off(w, h, u, v);
            out[o >> 1] |= (uint8_t)((cls[(size_t)v * w + u] & 15) << ((o & 1) * 4));
        }
    return nb;
}

// 一帧 fmt 2：类别按 cls(u, v) = (u * 3 + v * 5) % (maxc + 1)，视角号 gtok，锚点 (100.0 m, 200.0 m)，坐标系 fr
static size_t frame4(uint8_t *p, int w, int h, int au, int av, int ncls, int maxc, uint16_t gtok, int fr, uint8_t **cls_out)
{
    memset(p, 0, 44);
    p[0] = 44;
    p[1] = MAPFC_FMT_CLS4_DEFLATE;
    put16(p + 2, gtok);
    put16(p + 4, fr);
    put32(p + 6, 1000);
    put32(p + 10, 2000);
    put16(p + 24, 1000);
    put16(p + 26, 1000);
    put16(p + 32, w);
    put16(p + 34, h);
    put16(p + 36, au);
    put16(p + 38, av);
    put16(p + 40, ncls);
    uint8_t *cls = malloc((size_t)w * h), *pk = malloc((size_t)w * h / 2 + 1);
    for (int v = 0; v < h; v++)
        for (int u = 0; u < w; u++) cls[(size_t)v * w + u] = (uint8_t)((u * 3 + v * 5) % (maxc + 1));
    size_t nb = pack4(cls, w, h, pk);
    size_t n = 44 + deflate_raw(pk, nb, p + 44, 1 << 20);
    free(pk);
    if (cls_out) *cls_out = cls;
    else free(cls);
    return n;
}

static void test_cls4(void)
{
    static const int WH[][2] = {{40, 30}, {17, 1}, {1, 33}, {33, 17}, {530, 530}, {640, 512}};
    for (size_t k = 0; k < sizeof WH / sizeof WH[0]; k++) {
        int w = WH[k][0], h = WH[k][1];
        uint8_t *cls;
        size_t n = frame4(buf, w, h, 0, 0, 16, 15, 0x4242, 7, &cls);
        mapfc_head_t hd;
        CHECK(mapfc_head(buf, n, &hd));
        CHECK(hd.fmt == MAPFC_FMT_CLS4_DEFLATE && hd.pal == NULL && hd.ncol == 16);
        CHECK_EQ(mapfc_bytes(&hd), ((size_t)w * h + 1) / 2);
        CHECK(mapfc_inflate(&hd, NULL));
        mapfc_t f = {0};
        CHECK(mapfc_store(&f, &hd, 0, a, free));
        CHECK_EQ(f.cap, ((size_t)w * h + 1) / 2);   // 常驻内存是 8 位的一半
        int bad = 0;
        for (int v = 0; v < h; v++)
            for (int u = 0; u < w; u++)
                if (mapfc_idx(&f, mapfc_tile_off(w, h, u, v)) != cls[(size_t)v * w + u]) bad++;
        CHECK_EQ(bad, 0);   // 往返：每个像素的类别和发的一样
        mapfc_free(&f, free);
        free(cls);
    }
    // 530×530：两帧 4 位 = 一帧 8 位
    mapfc_head_t hd = {.fmt = MAPFC_FMT_CLS4_DEFLATE, .w = 530, .h = 530};
    CHECK_EQ(2 * mapfc_bytes(&hd), 530 * 530);

    // 类别越界：声明 4 类、发了 5 类
    mapfc_head_t h;
    size_t n = frame4(buf, 40, 30, 0, 0, 4, 4, 0x4242, 7, NULL);
    CHECK(mapfc_head(buf, n, &h) && !mapfc_inflate(&h, NULL));
    n = frame4(buf, 40, 30, 0, 0, 5, 4, 0x4242, 7, NULL);
    CHECK(mapfc_head(buf, n, &h) && mapfc_inflate(&h, NULL));
    // 奇数个像素：最后一字节的高 4 位是填充，不查
    n = frame4(buf, 3, 3, 0, 0, 2, 1, 0x4242, 7, NULL);
    CHECK(mapfc_head(buf, n, &h) && mapfc_inflate(&h, NULL));
    // 类别数超过 16、0 都不认
    n = frame4(buf, 40, 30, 0, 0, 16, 15, 0x4242, 7, NULL);
    put16(buf + 40, 17);
    CHECK(!mapfc_head(buf, n, &h));
    put16(buf + 40, 0);
    CHECK(!mapfc_head(buf, n, &h));
    // 解出来多一个字节（谎报宽）
    n = frame4(buf, 40, 30, 0, 0, 16, 15, 0x4242, 7, NULL);
    put16(buf + 32, 39);
    CHECK(mapfc_head(buf, n, &h) && !mapfc_inflate(&h, NULL));

    // 能不能用：fmt 2 比视角号，不比样式号（换配色不用等新帧）
    mapfc_t f = {0};
    n = frame4(buf, 40, 30, 20, 20, 16, 15, 0x4242, 7, NULL);
    CHECK(mapfc_head(buf, n, &h) && mapfc_store(&f, &h, 1000, a, free));
    CHECK_EQ(mapfc_usable(&f, 0x1111, 0x4242, 7, 100, 200, 1000), MAPFC_OK);
    CHECK_EQ(mapfc_usable(&f, 0x2222, 0x4242, 7, 100, 200, 1000), MAPFC_OK);
    CHECK_EQ(mapfc_usable(&f, 0x4242, 0x4343, 7, 100, 200, 1000), MAPFC_STYLE);
    mapfc_free(&f, free);
}

// ---- fmt 3：8 位混色下标 + 混色表 ----
// 按分块顺序排、一个像素一字节，同手机 FullColor.pack8。下标 idx(u, v) = (u * 3 + v * 5) % ncol，
// 混色表第 i 条：类 a = i % 16、类 b = (i + 1) % 16、t = i * 7 % 256
static size_t frame8(uint8_t *p, int w, int h, int ncol, int maxidx, uint8_t **idx_out)
{
    memset(p, 0, 44);
    p[0] = 44;
    p[1] = MAPFC_FMT_MIX8_DEFLATE;
    put16(p + 2, 0x4242);
    put16(p + 4, 7);
    put32(p + 6, 1000);
    put32(p + 10, 2000);
    put16(p + 24, 1000);
    put16(p + 26, 1000);
    put16(p + 32, w);
    put16(p + 34, h);
    put16(p + 40, ncol);
    size_t n = 44;
    for (int i = 0; i < ncol; i++, n += 2) p[n] = (uint8_t)(i % 16 | (i + 1) % 16 << 4), p[n + 1] = (uint8_t)(i * 7 % 256);
    uint8_t *idx = malloc((size_t)w * h), *pk = malloc((size_t)w * h);
    for (int v = 0; v < h; v++)
        for (int u = 0; u < w; u++) {
            uint8_t k = (uint8_t)((u * 3 + v * 5) % (maxidx + 1));
            idx[(size_t)v * w + u] = k;
            pk[mapfc_tile_off(w, h, u, v)] = k;
        }
    n += deflate_raw(pk, (size_t)w * h, p + n, 1 << 20);
    free(pk);
    if (idx_out) *idx_out = idx;
    else free(idx);
    return n;
}

static void test_mix8(void)
{
    static const int WH[][2] = {{40, 30}, {17, 1}, {33, 17}, {530, 530}};
    for (size_t k = 0; k < sizeof WH / sizeof WH[0]; k++) {
        int w = WH[k][0], h = WH[k][1];
        uint8_t *idx;
        size_t n = frame8(buf, w, h, 200, 199, &idx);
        mapfc_head_t hd;
        CHECK(mapfc_head(buf, n, &hd));
        CHECK(hd.fmt == MAPFC_FMT_MIX8_DEFLATE && hd.pal == buf + 44 && hd.ncol == 200);
        CHECK(mapfc_classy(hd.fmt));
        CHECK_EQ(mapfc_bytes(&hd), (size_t)w * h);
        CHECK(mapfc_inflate(&hd, NULL));
        mapfc_t f = {0};
        CHECK(mapfc_store(&f, &hd, 0, a, free));
        int bad = 0;
        for (int v = 0; v < h; v++)
            for (int u = 0; u < w; u++)
                if (mapfc_idx(&f, mapfc_tile_off(w, h, u, v)) != idx[(size_t)v * w + u]) bad++;
        CHECK_EQ(bad, 0);   // 往返：手机已按分块排好，原样解出
        CHECK_EQ(f.pal[5], 5 | 6 << 4 | 35 << 8);   // 混色表照存
        CHECK_EQ(f.pal[199], 7 | 8 << 4 | (199 * 7 % 256) << 8);
        CHECK_EQ(f.pal[200], 0);
        mapfc_free(&f, free);
        free(idx);
    }
    // 下标超出混色表：声明 10 条、发了 11 种下标
    mapfc_head_t h;
    size_t n = frame8(buf, 40, 30, 10, 10, NULL);
    CHECK(mapfc_head(buf, n, &h) && !mapfc_inflate(&h, NULL));
    n = frame8(buf, 40, 30, 11, 10, NULL);
    CHECK(mapfc_head(buf, n, &h) && mapfc_inflate(&h, NULL));
    // 表长超过 256 不认；表没发全不认
    put16(buf + 40, 257);
    CHECK(!mapfc_head(buf, n, &h));
    put16(buf + 40, 11);
    CHECK(!mapfc_head(buf, 44 + 2 * 11, &h));

    // 能不能用：和 fmt 2 一样比视角号，不比样式号（颜色在表盘）
    mapfc_t f = {0};
    n = frame8(buf, 40, 30, 16, 15, NULL);
    CHECK(mapfc_head(buf, n, &h) && mapfc_store(&f, &h, 1000, a, free));
    CHECK_EQ(mapfc_usable(&f, 0x1111, 0x4242, 7, 100, 200, 1000), MAPFC_OK);
    CHECK_EQ(mapfc_usable(&f, 0x4242, 0x4343, 7, 100, 200, 1000), MAPFC_STYLE);
    mapfc_free(&f, free);

    // 混色表换成颜色：t = 0 是纯 a，t = 128 是一半
    uint32_t cls[MAPFC_NCLS] = {0}, out[3];
    cls[1] = 0x000000, cls[2] = 0xFFFFFF, cls[3] = 0x204060;
    uint16_t mix[3] = {3 | 3 << 4, 1 | 2 << 4 | 128 << 8, 2 | 3 << 4 | 255 << 8};
    mapfc_mix_pal(cls, mix, 3, out);
    CHECK_EQ(out[0], 0x204060);
    CHECK_EQ(out[1], 0x808080);
    CHECK_EQ(out[2], mapfc_mix(0xFFFFFF, 0x204060, 255));
}

// 能力位协商的四种组合：老 App 只发 fmt 1，新 App 只在仪表报能力位 15 时发 fmt 2。新固件两种都认；
// 老固件（只认 fmt 1）不认 fmt 2（新 App 也不会发给它）
static bool old_fw_head(const uint8_t *p, size_t n, mapfc_head_t *h)
{
    return mapfc_head(p, n, h) && h->fmt == MAPFC_FMT_IDX8_DEFLATE;
}
static int app_fmt(bool new_app, bool fw_cap15) { return new_app && fw_cap15 ? MAPFC_FMT_CLS4_DEFLATE : MAPFC_FMT_IDX8_DEFLATE; }

static void test_negotiate(void)
{
    for (int app = 0; app < 2; app++)
        for (int fw = 0; fw < 2; fw++) {
            int fmt = app_fmt(app, fw);
            size_t n = fmt == MAPFC_FMT_CLS4_DEFLATE ? frame4(buf, 40, 30, 20, 20, 16, 15, 0x4242, 7, NULL)
                                                     : frame(buf, 44, 40, 30, 20, 20, 0, 1000, 4, 3);
            mapfc_head_t h;
            bool ok = fw ? mapfc_head(buf, n, &h) && mapfc_inflate(&h, NULL) : old_fw_head(buf, n, &h) && mapfc_inflate(&h, NULL);
            if (fw) CHECK(ok);   // 新固件：老 App 的 fmt 1、新 App 的 fmt 2 都收
            else CHECK(fmt == MAPFC_FMT_IDX8_DEFLATE && ok);   // 老固件只会收到 fmt 1
            CHECK_EQ(fmt == MAPFC_FMT_CLS4_DEFLATE, app && fw);
        }
}

// 类别调色板（A2）：颜色从样式来；四舍五入到 565 和手机量化一样
static void test_cls_pal(void)
{
    const uint32_t col[4] = {0x2A3542, 0x4E5B6C, 0x2B4739, 0x1C3552};
    uint32_t p[MAPFC_NCLS];
    mapfc_cls_pal(col, 0x52C98E, 0x2C6ECF, 0, 0x384556, 0x192028, p);
    CHECK_EQ(p[MAPFC_C_GROUND], 0x2A3542);
    CHECK_EQ(p[MAPFC_C_ROAD_MINOR], 0x4E5B6C);
    CHECK_EQ(p[MAPFC_C_ROAD_MAIN], 0x4E5B6C);
    CHECK_EQ(p[MAPFC_C_GREEN], 0x2B4739);
    CHECK_EQ(p[MAPFC_C_WATER], 0x1C3552);
    CHECK_EQ(p[MAPFC_C_ROOF], 0x384556);
    CHECK_EQ(p[MAPFC_C_ROOF_SP], 0x384556);
    CHECK_EQ(p[MAPFC_C_SIDE_DARK], 0x192028);
    CHECK_EQ(p[MAPFC_C_SIDE_LIT], 0x222B35);   // 街区往背光色混一半（手机老办法 mix(街区, 黑, 0.2) 是 0x222A35，差 1）
    CHECK_EQ(p[MAPFC_C_ROUTE], 0x52C98E);
    CHECK_EQ(p[MAPFC_C_ROUTE_EDGE], 0x2C6ECF);
    CHECK_EQ(p[MAPFC_C_PASSED], 0);
    CHECK_EQ(p[MAPFC_C_ROAD_EDGE], mapfc_mix(0x2A3542, 0x4E5B6C, 128));
    // 没有楼块的表盘：楼的类别按街区色
    mapfc_cls_pal(col, 1, 2, 3, 0, 0, p);
    CHECK_EQ(p[MAPFC_C_ROOF], 0x2A3542);
    CHECK_EQ(p[MAPFC_C_SIDE_MID], 0x2A3542);
    // 565 四舍五入：手机 to565 一样
    CHECK_EQ(mapfc_to565(0xFFFFFF), 0xFFFF);
    CHECK_EQ(mapfc_to565(0x000000), 0);
    CHECK_EQ(mapfc_to565(0x2A3542), (((0x2A * 31 + 127) / 255) << 11) | (((0x35 * 63 + 127) / 255) << 5) | ((0x42 * 31 + 127) / 255));
    CHECK_EQ(mapfc_mix(0x000000, 0xFFFFFF, 128), 0x808080);
    CHECK_EQ(mapfc_mix(0x123456, 0xABCDEF, 0), 0x123456);
}

// 新旧两帧（A8）：fmt 2 换上新帧时现在这帧降为上一帧；fmt 1、视角或坐标系变了不留；上一帧原来的内存放掉
static int s_frees;
static void cfree(void *p) { if (p) s_frees++; free(p); }

static void test_push(void)
{
    mapfc_t cur = {0}, old = {0}, fresh = {0};
    mapfc_head_t h;
    size_t n = frame4(buf, 40, 30, 20, 20, 16, 15, 0x4242, 7, NULL);
    CHECK(mapfc_head(buf, n, &h));
    CHECK(mapfc_store(&fresh, &h, 1000, a, free));
    mapfc_push(&cur, &old, &fresh, cfree);
    CHECK(cur.have && !old.have && !fresh.px);
    uint8_t *p1 = cur.px;
    // 第二帧：用上一帧的缓冲（这里还没有）解，换上后第一帧降为上一帧
    CHECK(mapfc_store(&fresh, &h, 2000, a, free));
    uint8_t *p2 = fresh.px;
    mapfc_push(&cur, &old, &fresh, cfree);
    CHECK(cur.px == p2 && old.px == p1 && old.have && old.t_ms == 2000);
    // 第三帧：调用方先把上一帧的缓冲拿走当新帧的缓冲（ride_state.c fc_feed4），原地解
    fresh.px = old.px;
    fresh.cap = old.cap;
    memset(&old, 0, sizeof old);
    CHECK(mapfc_store(&fresh, &h, 3000, a, free) && fresh.px == p1);
    s_frees = 0;
    mapfc_push(&cur, &old, &fresh, cfree);
    CHECK(cur.px == p1 && old.px == p2 && s_frees == 0);   // 两块内存轮着用，不申请不放
    // 视角号变了（换了视角不同的表盘）：不留上一帧
    n = frame4(buf, 40, 30, 20, 20, 16, 15, 0x4343, 7, NULL);
    CHECK(mapfc_head(buf, n, &h) && mapfc_store(&fresh, &h, 4000, a, free));
    s_frees = 0;
    mapfc_push(&cur, &old, &fresh, cfree);
    CHECK(!old.have && !old.px && s_frees == 2);
    // fmt 1：不留
    n = frame(buf, 44, 40, 30, 20, 20, 0, 1000, 4, 3);
    CHECK(mapfc_head(buf, n, &h) && mapfc_store(&fresh, &h, 5000, a, free));
    mapfc_push(&cur, &old, &fresh, cfree);
    CHECK(cur.h.fmt == MAPFC_FMT_IDX8_DEFLATE && !old.have);
    mapfc_free(&cur, free);
    mapfc_free(&old, free);
}

// 帧盖没盖满视野（A8 什么时候放掉上一帧）
static void test_covers(void)
{
    mapfc_head_t h;
    // 530×530，车（锚点）在 (265, 307)：同 M04 的 466 圆屏、车在 (233, 275)、每边多 32
    size_t n = frame4(buf, 530, 530, 265, 307, 16, 15, 0x4242, 7, NULL);
    CHECK(mapfc_head(buf, n, &h));
    mapfc_xf_t x;
    mapfc_xform(&h, 100, 200, 0, &x);   // 车在锚点、朝向同帧
    CHECK(mapfc_covers(&h, &x, 233, 275, 0, 0, 465, 465, 233, 233, 233));
    // 往前开 30 m（30 像素）：还在 32 像素的边里
    mapfc_xform(&h, 100, 230, 0, &x);
    CHECK(mapfc_covers(&h, &x, 233, 275, 0, 0, 465, 465, 233, 233, 233));
    // 往前开 40 m：上沿露出 8 像素
    mapfc_xform(&h, 100, 240, 0, &x);
    CHECK(!mapfc_covers(&h, &x, 233, 275, 0, 0, 465, 465, 233, 233, 233));
    // 圆屏：方形的四个角不算。原地转 20° 圆还在图里（图的内切圆半径 265，车在圆心下 42 像素，转 20° 圆心只挪约 15 像素）；
    // 按方形算的话 20° 角就出去了。转 60° 圆心挪 42 像素，圆边出去了
    mapfc_xform(&h, 100, 200, 20, &x);
    CHECK(mapfc_covers(&h, &x, 233, 275, 0, 0, 465, 465, 233, 233, 233));
    CHECK(!mapfc_covers(&h, &x, 233, 275, 0, 0, 465, 465, 233, 233, 0));
    mapfc_xform(&h, 100, 200, 60, &x);
    CHECK(!mapfc_covers(&h, &x, 233, 275, 0, 0, 465, 465, 233, 233, 233));
    // 地图区只有上半屏（矩形裁掉下半）：往后退 40 m 时下面露出的地方不在地图区里
    mapfc_xform(&h, 100, 160, 0, &x);
    CHECK(!mapfc_covers(&h, &x, 233, 275, 0, 0, 465, 465, 233, 233, 233));
    CHECK(mapfc_covers(&h, &x, 233, 275, 0, 0, 465, 300, 233, 233, 233));
}

// 四色底图放掉、要回来（A4）：全彩帧（fmt 2）连续 10 s 能用才放；回退时要，没到 8 s 后再要；到了回到平常
static void test_hold(void)
{
    mapfc_hold_t s = {0};
    int64_t t = 100000;
    CHECK_EQ(mapfc_hold_step(&s, true, true, true, t), MAPFC_HOLD_NONE);
    CHECK_EQ(mapfc_hold_step(&s, true, true, true, t + 9999), MAPFC_HOLD_NONE);
    CHECK_EQ(mapfc_hold_step(&s, false, true, true, t + 10000), MAPFC_HOLD_NONE);   // 中间断了一下：重新计时，也不要（没放）
    CHECK_EQ(mapfc_hold_step(&s, true, true, true, t + 11000), MAPFC_HOLD_NONE);
    CHECK_EQ(mapfc_hold_step(&s, true, true, true, t + 20999), MAPFC_HOLD_NONE);
    CHECK(mapfc_hold_keep4(&s));
    CHECK_EQ(mapfc_hold_step(&s, true, true, true, t + 21000), MAPFC_HOLD_RELEASE);
    CHECK(s.released && !mapfc_hold_keep4(&s));   // 放了以后再来的四色底图只记头
    CHECK_EQ(mapfc_hold_step(&s, true, true, false, t + 30000), MAPFC_HOLD_NONE);
    // 回退：马上要一次，8 s 内不重复，到了 8 s 再要
    CHECK_EQ(mapfc_hold_step(&s, false, true, false, t + 40000), MAPFC_HOLD_ASK);
    CHECK(mapfc_hold_keep4(&s));   // 在要：来了就存
    CHECK_EQ(mapfc_hold_step(&s, false, true, false, t + 47999), MAPFC_HOLD_NONE);
    CHECK_EQ(mapfc_hold_step(&s, false, true, false, t + 48000), MAPFC_HOLD_ASK);
    mapfc_hold_got4(&s);
    CHECK(!s.released && s.asked_ms == 0);
    CHECK_EQ(mapfc_hold_step(&s, false, true, true, t + 60000), MAPFC_HOLD_NONE);
    // 全彩帧回来了，在要的那张还没到：不用了，到了也只记头
    s = (mapfc_hold_t){0};
    mapfc_hold_step(&s, true, true, true, t);
    CHECK_EQ(mapfc_hold_step(&s, true, true, true, t + 10000), MAPFC_HOLD_RELEASE);
    CHECK_EQ(mapfc_hold_step(&s, false, true, false, t + 11000), MAPFC_HOLD_ASK);
    CHECK_EQ(mapfc_hold_step(&s, true, true, false, t + 12000), MAPFC_HOLD_NONE);
    CHECK(!mapfc_hold_keep4(&s));
    // 老 App（fmt 1）：不放（不知道它认不认 G,MR）
    s = (mapfc_hold_t){0};
    mapfc_hold_step(&s, true, false, true, t);
    CHECK_EQ(mapfc_hold_step(&s, true, false, true, t + 60000), MAPFC_HOLD_NONE);
    CHECK(!s.released);
    // 没有四色底图：没东西放
    s = (mapfc_hold_t){0};
    mapfc_hold_step(&s, true, true, false, t);
    CHECK_EQ(mapfc_hold_step(&s, true, true, false, t + 60000), MAPFC_HOLD_NONE);
}

// S2：C59 路口表盘（car_junction）的帧 530×388、锚点 (265, 294)，倾斜视角锚点处横向 1200、纵向约 1465 mm/px。
// 锚点放在车前方（A10 提前量，最多 80 m）：车在锚点后面 80 m 也还在帧里，不会判「车开出全彩帧」。
// 真机一直判 AWAY 的原因是 #p 按 GCJ-02 投影、帧锚点按 WGS-84（杭州一带差约 500 m），App 已改成 #p 也按 WGS-84
static void test_junction_388(void)
{
    mapfc_t f = {0};
    mapfc_head_t h;
    size_t n = frame4(buf, 530, 388, 265, 294, 16, 15, 0x4242, 7, NULL);
    put16(buf + 24, 1200);
    put16(buf + 26, 1465);
    buf[30] = 30;   // 真机相机倾角被高德限到 30（帧头照实际填）
    CHECK(mapfc_head(buf, n, &h) && mapfc_store(&f, &h, 1000, a, free));
    CHECK(h.av < h.h && h.h - h.av == 94);
    CHECK_EQ(mapfc_usable(&f, 1, 0x4242, 7, 100, 200, 1000), MAPFC_OK);       // 车正在锚点
    CHECK_EQ(mapfc_usable(&f, 1, 0x4242, 7, 100, 170, 1000), MAPFC_OK);       // 锚点后 30 m
    CHECK_EQ(mapfc_usable(&f, 1, 0x4242, 7, 100, 120, 1000), MAPFC_OK);       // 锚点后 80 m（提前量上限）
    mapfc_xf_t x;
    mapfc_xform(&h, 100, 120, 0, &x);
    CHECK(x.cv > 294 && x.cv < 388);
    // 同一个车位置按 GCJ-02 投影（东约 +434 m、北约 −266 m）：出帧，就是实车上看到的一直回退四色
    CHECK_EQ(mapfc_usable(&f, 1, 0x4242, 7, 100 + 434, 200 - 266, 1000), MAPFC_AWAY);
    mapfc_free(&f, free);
}

// 换表盘（视角号变了）、新视角的帧还没到：fmt 2 的帧按比例缩放当过渡帧画，fmt 1 不行（带着旧表盘的颜色）
static void test_interim(void)
{
    mapfc_t f = {0};
    mapfc_head_t h;
    size_t n = frame4(buf, 530, 388, 265, 294, 16, 15, 0x4242, 7, NULL);
    put16(buf + 24, 1200);
    CHECK(mapfc_head(buf, n, &h) && mapfc_store(&f, &h, 1000, a, free));
    CHECK_EQ(mapfc_interim(&f, 0x4242, 7, 100, 200, 1000), MAPFC_STYLE);    // 视角一样：不是过渡，走 mapfc_usable
    CHECK_EQ(mapfc_interim(&f, 0x4343, 7, 100, 200, 1000), MAPFC_OK);       // 换到别的地图表盘
    CHECK_EQ(mapfc_interim(&f, 0x4343, 8, 100, 200, 1000), MAPFC_FRAME);
    CHECK_EQ(mapfc_interim(&f, 0x4343, 7, 100, 200, 1001 + MAPFC_MAX_AGE_MS), MAPFC_OLD);
    // 暗色地图 0.42 m/px：屏幕一像素 = 帧里 0.35 像素；车头转 90° 时 cs、sn 一起乘 k
    float k = mapfc_interim_k(&f.h, 0.42f);
    CHECK_NEAR(k, 0.35f, 1e-4);
    mapfc_xf_t x;
    mapfc_xform_k(&f.h, 100, 200, 90, k, &x);
    CHECK_NEAR(x.cs, 0, 1e-4);
    CHECK_NEAR(x.sn, 0.35f, 1e-4);
    CHECK_NEAR(x.cu, 265, 1e-3);
    mapfc_free(&f, free);
    // fmt 1 不当过渡帧
    n = frame(buf, 44, 40, 30, 20, 20, 0, 1000, 4, 3);
    CHECK(mapfc_head(buf, n, &h) && mapfc_store(&f, &h, 1000, a, free));
    CHECK_EQ(mapfc_interim(&f, 0x4343, 7, 100, 200, 1000), MAPFC_STYLE);
    mapfc_free(&f, free);
}

// S1 / 架构 2：切表盘只发订阅变更。地图表盘 → 地图表盘只有一条新样式（不先发 G,MS,0）；地图 → 非地图发一次 0；
// 进菜单（不调 begin/end）不发；回到同一个地图表盘、样式一样不重复发
static void test_subscription(void)
{
    mapfc_sub_t s;
    mapfc_sub_init(&s);
    const char *A = "G,MS,111,0,0,466,466", *B = "G,MS,222,0,0,466,324";
    // 开机进暗色地图
    mapfc_sub_begin(&s);
    mapfc_sub_map(&s);
    CHECK(mapfc_sub_style(&s, A) && strcmp(s.told, A) == 0);
    CHECK(!mapfc_sub_end(&s, "G,MS,0"));
    // 左右滑到 C59 路口（另一个地图表盘）：旧对象删掉不报，只报新样式
    mapfc_sub_begin(&s);
    mapfc_sub_map(&s);
    const char *o = mapfc_sub_style(&s, B);
    CHECK(o && strcmp(o, B) == 0);
    CHECK(!mapfc_sub_end(&s, "G,MS,0"));
    // 进选择页又回来（同一个表盘、同一个样式）：什么都不发
    mapfc_sub_begin(&s);
    mapfc_sub_map(&s);
    CHECK(!mapfc_sub_style(&s, B));
    CHECK(!mapfc_sub_end(&s, "G,MS,0"));
    // 换到不画地图的表盘：发一次 0；再换一个不画地图的：不重复
    mapfc_sub_begin(&s);
    o = mapfc_sub_end(&s, "G,MS,0");
    CHECK(o && strcmp(o, "G,MS,0") == 0);
    mapfc_sub_begin(&s);
    CHECK(!mapfc_sub_end(&s, "G,MS,0"));
}

int main(void)
{
    RUN(test_head_inflate);
    RUN(test_usable);
    RUN(test_tiles);
    RUN(test_xform);
    RUN(test_cls4);
    RUN(test_mix8);
    RUN(test_negotiate);
    RUN(test_cls_pal);
    RUN(test_push);
    RUN(test_covers);
    RUN(test_hold);
    RUN(test_junction_388);
    RUN(test_interim);
    RUN(test_subscription);
    return DONE();
}
