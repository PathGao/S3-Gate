// 截屏打包：缩一半取平均、行程编码、缓冲不够返回 0。解码对照 tools/devlink/devlink/media.py（test_bridge.py 测 PNG）
#include <stdlib.h>
#include <string.h>
#include "check.h"
#include "dl_snap.h"

// 解回 h×h 像素，返回像素数
static int unpack(const uint8_t *p, size_t n, uint16_t *out, int max)
{
    int k = 0;
    for (size_t i = 0; i + 3 <= n; i += 3) {
        if (p[i] == 0) return -1;
        for (int j = 0; j < p[i]; j++) {
            if (k >= max) return -1;
            out[k++] = (uint16_t)(p[i + 1] | p[i + 2] << 8);
        }
    }
    return k;
}

static void test_flat(void)
{
    enum { W = 466, H = W / 2 };
    uint16_t *fb = malloc(W * W * 2);
    for (int i = 0; i < W * W; i++) fb[i] = 0x1234;
    uint8_t *out = malloc(DL_SNAP_CAP(W));
    size_t n = dl_snap_pack(fb, W, out, DL_SNAP_CAP(W));
    CHECK(n == (size_t)((H * H + 254) / 255) * 3);   // 纯色：每 255 个一段
    uint16_t *px = malloc(H * H * 2);
    CHECK(unpack(out, n, px, H * H) == H * H);
    int bad = 0;
    for (int i = 0; i < H * H; i++) bad += px[i] != 0x1234;
    CHECK(bad == 0);
    CHECK(dl_snap_pack(fb, W, out, n - 1) == 0);   // 差一个字节放不下
    free(fb);
    free(out);
    free(px);
}

static void test_avg_and_worst(void)
{
    enum { W = 8, H = 4 };
    uint16_t fb[W * W];
    // 每个 2×2 块：白、黑、白、黑 → 各分量 (31+0+31+0+2)/4 = 16、(63+0+63+0+2)/4 = 32
    for (int y = 0; y < W; y++)
        for (int x = 0; x < W; x++) fb[y * W + x] = ((x + y) & 1) ? 0xFFFF : 0x0000;
    uint8_t out[DL_SNAP_CAP(W)];
    size_t n = dl_snap_pack(fb, W, out, sizeof out);
    uint16_t px[H * H];
    CHECK(unpack(out, n, px, H * H) == H * H);
    CHECK(px[0] == (16 << 11 | 32 << 5 | 16));
    CHECK(n == 3);
    // 每个像素都不同：最坏情况正好 DL_SNAP_CAP
    for (int y = 0; y < W; y++)
        for (int x = 0; x < W; x++) fb[y * W + x] = (uint16_t)((y / 2) * H + x / 2) << 5;
    n = dl_snap_pack(fb, W, out, sizeof out);
    CHECK(n == DL_SNAP_CAP(W));
    CHECK(unpack(out, n, px, H * H) == H * H);
    CHECK(px[H * H - 1] == (uint16_t)((H * H - 1) << 5));
}

int main(void)
{
    RUN(test_flat);
    RUN(test_avg_and_worst);
    return DONE();
}
