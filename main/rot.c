#include "rot.h"
#include <math.h>
#include <stdbool.h>

#define MASK 0x07E0F81Fu
#define GROUP 64   // 一次处理的最多行数（栈上存每行的圆内范围）

static inline uint16_t swap16(uint16_t v) { return (uint16_t)((v >> 8) | (v << 8)); }

// RGB565 拆开成 绿__红___蓝 的间隔形式，一次乘法同时给三个通道加权，各通道之间留够进位空间。
static inline uint32_t spread(uint16_t c) { return ((uint32_t)c | ((uint32_t)c << 16)) & MASK; }
static inline uint32_t mix(uint32_t a, uint32_t b, uint32_t w) { return ((a * (32 - w) + b * w) >> 5) & MASK; }

// 屏幕第 py 行落在圆里的那段 [xs, xe]，圆外两头涂黑；整行在圆外时 xs > xe
static void row_span(int W, int py, uint16_t *d, int *pxs, int *pxe)
{
    const float R = W * 0.5f;
    float dyf = py + 0.5f - R;
    float h2 = R * R - dyf * dyf;
    int xs = W, xe = -1;
    if (h2 > 0) {
        float hw = sqrtf(h2);
        xs = (int)(R - hw);
        xe = (int)(R + hw);
        if (xs < 0) xs = 0;
        if (xe > W - 1) xe = W - 1;
    }
    for (int px = 0; px < xs && px < W; px++) d[px] = 0;
    for (int px = (xe + 1 > 0 ? xe + 1 : 0); px < W; px++) d[px] = 0;
    *pxs = xs;
    *pxe = xe;
}

// 正好 90°/270°：取样点落在整数像素上（双线性权重为 0），屏幕一行就是画面的一列。
// 按列走：画面一行里连着的 rows 个像素一次读完，分别填进这一段各行的同一列，读 PSRAM 是连续的
static void quarter(const uint16_t *src, int W, int y0, int rows, bool cw, uint16_t *dst)
{
    int xs[GROUP], xe[GROUP], lo = W, hi = -1;
    for (int row = 0; row < rows; row++) {
        row_span(W, y0 + row, dst + row * W, &xs[row], &xe[row]);
        if (xs[row] < lo) lo = xs[row];
        if (xe[row] > hi) hi = xe[row];
    }
    for (int px = lo; px <= hi; px++) {
        // 90°：屏幕 (px, py) 取画面 (py, W-1-px)；270°：取画面 (W-1-py, px)
        const uint16_t *p = cw ? src + (W - 1 - px) * W + y0 : src + px * W + (W - 1 - y0);
        int step = cw ? 1 : -1;
        uint16_t *d = dst + px;
        for (int row = 0; row < rows; row++, p += step, d += W)
            if (px >= xs[row] && px <= xe[row]) *d = swap16(*p);
    }
}


// 其余角度：屏幕上的点 p 取画面上 R(-deg)·(p - 中心) + 中心，双线性（180° 单独走整数搬运）。
// 实测（2026-12，30°）改成按 32 列竖条走反而更慢（91 vs 63 ms 一帧），所以一行走到底
static void bilinear(const uint16_t *src, int W, int y0, int rows, const rot_t *r, uint16_t *dst)
{
    const int32_t C16 = (int32_t)((W - 1) << 15); // 中心 (W-1)/2，Q16
    for (int row = 0; row < rows; row++) {
        int py = y0 + row;
        uint16_t *d = dst + row * W;
        int xs, xe;
        row_span(W, py, d, &xs, &xe);
        if (xs > xe) continue;
        // 离中心的距离用 2 倍整数表示，避免 0.5 像素的小数。
        int32_t dx2 = 2 * xs - (W - 1), dy2 = 2 * py - (W - 1);
        int32_t fx = ((dx2 * r->cos16 + dy2 * r->sin16) >> 1) + C16;
        int32_t fy = ((-dx2 * r->sin16 + dy2 * r->cos16) >> 1) + C16;
        // 180°：取样点正好落在整数像素上，双线性的权重是 0，结果就是那个像素。直接倒着搬
        if (r->sin16 == 0 && !((fx | fy) & 0xFFFF)) {
            int sx = fx >> 16, sy = fy >> 16, stx = r->cos16 >> 16;
            int ex = sx + stx * (xe - xs);
            if ((unsigned)sx < (unsigned)W && (unsigned)sy < (unsigned)W && (unsigned)ex < (unsigned)W) {
                const uint16_t *p = src + sy * W + sx;
                for (int px = xs; px <= xe; px++, p += stx) d[px] = swap16(*p);
                continue;
            }
        }
        for (int px = xs; px <= xe; px++, fx += r->cos16, fy -= r->sin16) {
            int sx = fx >> 16, sy = fy >> 16;
            uint16_t v = 0;
            if ((unsigned)sx < (unsigned)(W - 1) && (unsigned)sy < (unsigned)(W - 1)) {
                const uint16_t *p0 = src + sy * W + sx, *p1 = p0 + W;
                uint16_t a = p0[0], b = p0[1], c = p1[0], e = p1[1];
                if (a == b && a == c && a == e) {
                    v = a;   // 四个邻点同色（表盘大片纯色底）：混出来还是它，省掉拆分和四次乘法。结果逐位相同
                } else {
                    uint32_t ax = (fx >> 11) & 31, ay = (fy >> 11) & 31;
                    uint32_t m = mix(mix(spread(a), spread(b), ax), mix(spread(c), spread(e), ax), ay);
                    v = (uint16_t)(m | (m >> 16));
                }
            } else if ((unsigned)sx < (unsigned)W && (unsigned)sy < (unsigned)W) {
                v = src[sy * W + sx];
            }
            d[px] = swap16(v);
        }
    }
}

void rot_set(rot_t *r, int deg)
{
    deg %= 360;
    if (deg < 0) deg += 360;
    r->deg = deg;
    double rad = deg * M_PI / 180.0;
    r->cos16 = (int32_t)lround(cos(rad) * 65536.0);
    r->sin16 = (int32_t)lround(sin(rad) * 65536.0);
}

void rot_fill(const uint16_t *src, int W, int y0, int rows, const rot_t *r, uint16_t *dst)
{
    if (r->deg == 0) {
        const uint16_t *s = src + y0 * W;
        int n = W * rows, i = 0;
        if (!(((uintptr_t)s | (uintptr_t)dst) & 3)) {   // 对齐时一次换两个像素的字节序
            const uint32_t *s32 = (const uint32_t *)s;
            uint32_t *d32 = (uint32_t *)dst;
            for (; i < n / 2; i++) {
                uint32_t v = s32[i];
                d32[i] = ((v & 0x00FF00FFu) << 8) | ((v >> 8) & 0x00FF00FFu);
            }
            i *= 2;
        }
        for (; i < n; i++) dst[i] = swap16(s[i]);
        return;
    }
    for (int g = 0; g < rows; g += GROUP) {
        int n = rows - g < GROUP ? rows - g : GROUP;
        if (r->cos16 == 0 && (r->sin16 == 65536 || r->sin16 == -65536)) quarter(src, W, y0 + g, n, r->sin16 > 0, dst + g * W);
        else bilinear(src, W, y0 + g, n, r, dst + g * W);
    }
}

// 屏幕点 p 取画面点 f = R(-deg)(p - m) + m，反过来 p 的行 = s·(fx - m) + c·(fy - m) + m。
// 双线性在 f 处取 floor(f) 和 floor(f)+1，所以画面像素 q 影响的是 f 落在 (q-1, q+1) 里的屏幕点：
// 变了的那块先向外扩 1 个画面像素，四个角转到屏幕上取行的上下界，再各多 1 行抵 Q16 取整
void rot_rows(const rot_t *r, int W, int x1, int y1, int x2, int y2, int *lo, int *hi)
{
    float c = r->cos16 / 65536.0f, s = r->sin16 / 65536.0f, m = (W - 1) * 0.5f;
    float xs[2] = {x1 - 1 - m, x2 + 1 - m}, ys[2] = {y1 - 1 - m, y2 + 1 - m};
    float mn = 1e9f, mx = -1e9f;
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2; j++) {
            float py = s * xs[i] + c * ys[j] + m;
            if (py < mn) mn = py;
            if (py > mx) mx = py;
        }
    *lo = (int)floorf(mn) - 1;
    *hi = (int)ceilf(mx) + 1;
}

void rot_point(const rot_t *r, int W, int sx, int sy, int *cx, int *cy)
{
    float c = r->cos16 / 65536.0f, s = r->sin16 / 65536.0f, m = (W - 1) * 0.5f;
    float dx = sx - m, dy = sy - m;
    *cx = (int)lroundf(dx * c + dy * s + m);
    *cy = (int)lroundf(-dx * s + dy * c + m);
}
