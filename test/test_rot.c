// 主机上跑：cc -I main test/test_rot.c main/rot.c -lm -o /tmp/t && /tmp/t
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "rot.h"

#define W 466
static uint16_t src[W * W], out[W * W];

static uint16_t sw(uint16_t v) { return (uint16_t)((v >> 8) | (v << 8)); }
static uint16_t at(int x, int y) { return sw(out[y * W + x]); }

static void render(int deg)
{
    rot_t r;
    rot_set(&r, deg);
    for (int y = 0; y < W; y += 16) rot_fill(src, W, y, (W - y < 16) ? W - y : 16, &r, out + y * W);
}

// 参考：不带同色快路径的双线性（照 rot.c 的定点公式），只看圆内
static uint16_t ref_px(const uint16_t *s, const rot_t *r, int px, int py)
{
    const int32_t C16 = (int32_t)((W - 1) << 15);
    int32_t dx2 = 2 * px - (W - 1), dy2 = 2 * py - (W - 1);
    int32_t fx = ((dx2 * r->cos16 + dy2 * r->sin16) >> 1) + C16;
    int32_t fy = ((-dx2 * r->sin16 + dy2 * r->cos16) >> 1) + C16;
    int sx = fx >> 16, sy = fy >> 16;
    if ((unsigned)sx < (unsigned)(W - 1) && (unsigned)sy < (unsigned)(W - 1)) {
        const uint32_t M = 0x07E0F81Fu;
        const uint16_t *p0 = s + sy * W + sx, *p1 = p0 + W;
        uint32_t ax = (fx >> 11) & 31, ay = (fy >> 11) & 31;
#define SP(c) (((uint32_t)(c) | ((uint32_t)(c) << 16)) & M)
#define MX(a, b, w) ((((a) * (32 - (w)) + (b) * (w)) >> 5) & M)
        uint32_t m = MX(MX(SP(p0[0]), SP(p0[1]), ax), MX(SP(p1[0]), SP(p1[1]), ax), ay);
        return (uint16_t)(m | (m >> 16));
    }
    if ((unsigned)sx < (unsigned)W && (unsigned)sy < (unsigned)W) return s[sy * W + sx];
    return 0;
}

static unsigned rnd(void)
{
    static unsigned x = 12345;
    x = x * 1103515245u + 12345u;
    return x >> 8;
}

// 大片纯色 + 随机色块：快路径和混色路径都走到
static void make_frame(uint16_t *f)
{
    for (int i = 0; i < W * W; i++) f[i] = 0x2104;
    for (int k = 0; k < 300; k++) {
        int x = rnd() % W, y = rnd() % W, w = 1 + rnd() % 40, h = 1 + rnd() % 40;
        uint16_t c = (uint16_t)rnd();
        for (int yy = y; yy < y + h && yy < W; yy++)
            for (int xx = x; xx < x + w && xx < W; xx++) f[yy * W + xx] = c;
    }
}

static void check_fast_path(void)
{
    make_frame(src);
    static const int D[] = {1, 7, 30, 45, 133, 200, 271, 359};
    for (unsigned d = 0; d < sizeof D / sizeof D[0]; d++) {
        rot_t r;
        rot_set(&r, D[d]);
        render(D[d]);
        for (int y = 0; y < W; y++)
            for (int x = 0; x < W; x++) {
                float dx = x + 0.5f - W * 0.5f, dy = y + 0.5f - W * 0.5f;
                if (dx * dx + dy * dy > (W * 0.5f - 1) * (W * 0.5f - 1)) continue;   // 圆边那一圈按 row_span 取整，不比
                assert(at(x, y) == ref_px(src, &r, x, y));
            }
    }
}

static uint16_t out2[W * W];

static void check_split(void)
{
    make_frame(src);
    rot_t r;
    rot_set(&r, 30);
    render(30);
    // 每段 16 行再拆成 2 行一组，奇偶组分开算（模拟两个核各领一些组）
    for (int y = 0; y < W; y += 16) {
        int rows = W - y < 16 ? W - y : 16;
        for (int g = 0; g < rows; g += 2) {
            int n = rows - g < 2 ? rows - g : 2;
            rot_fill(src, W, y + g, n, &r, out2 + (y + g) * W);
        }
    }
    for (int i = 0; i < W * W; i++) assert(out[i] == out2[i]);
}

static void check_rows(void)
{
    static uint16_t a[W * W];
    make_frame(src);
    for (int t = 0; t < 60; t++) {
        int deg = t < 8 ? (int[]){0, 90, 180, 270, 45, 30, 1, 359}[t] : (int)(rnd() % 360);
        int x1 = rnd() % W, y1 = rnd() % W, x2 = x1 + rnd() % 60, y2 = y1 + rnd() % 60;
        if (x2 > W - 1) x2 = W - 1;
        if (y2 > W - 1) y2 = W - 1;
        rot_t r;
        rot_set(&r, deg);
        render(deg);
        for (int i = 0; i < W * W; i++) out2[i] = out[i];
        for (int i = 0; i < W * W; i++) a[i] = src[i];
        for (int y = y1; y <= y2; y++)
            for (int x = x1; x <= x2; x++) src[y * W + x] = (uint16_t)rnd();
        render(deg);
        int lo, hi;
        rot_rows(&r, W, x1, y1, x2, y2, &lo, &hi);
        for (int y = 0; y < W; y++) {
            if (y >= lo && y <= hi) continue;
            for (int x = 0; x < W; x++) assert(out[y * W + x] == out2[y * W + x]);
        }
        for (int i = 0; i < W * W; i++) src[i] = a[i];
    }
}

int main(void)
{
    // 画面：上半白、下半黑，中心附近一个红点块在正上方。
    for (int y = 0; y < W; y++)
        for (int x = 0; x < W; x++) src[y * W + x] = y < W / 2 ? 0xFFFF : 0x0000;
    for (int y = 40; y < 60; y++)
        for (int x = 223; x < 243; x++) src[y * W + x] = 0xF800;

    // 0°：原样，只交换字节
    render(0);
    assert(at(233, 50) == 0xF800 && at(233, 100) == 0xFFFF && at(233, 400) == 0x0000);

    // 顺时针 90°：上方的红块跑到右边，原来的上半白色到了右半
    render(90);
    assert(at(416, 233) == 0xF800);
    assert(at(350, 233) == 0xFFFF && at(100, 233) == 0x0000);

    // 180°：红块到下方
    render(180);
    assert(at(233, 416) == 0xF800);

    // 圆外一律黑，即使画面是白的
    render(30);
    assert(at(2, 2) == 0 && at(W - 3, 2) == 0);

    // 触摸换算与画面旋转互逆：屏幕右边的红块点回去落在画面正上方的红块里
    rot_t r;
    rot_set(&r, 90);
    int cx, cy;
    rot_point(&r, W, 416, 233, &cx, &cy);
    assert(abs(cx - 232) <= 1 && abs(cy - 49) <= 1);

    // 同色快路径和逐个混色逐位相同；切开分段算和一次算完逐位相同；脏块换算的行范围包住所有变了的行
    check_fast_path();
    check_split();
    check_rows();

    puts("rot: all passed");
    return 0;
}
