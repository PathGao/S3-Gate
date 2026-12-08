#include "dl_snap.h"

// 2×2 四个 RGB565 像素各分量取平均
static uint16_t avg4(uint16_t a, uint16_t b, uint16_t c, uint16_t d)
{
    unsigned r = ((a >> 11) + (b >> 11) + (c >> 11) + (d >> 11) + 2) / 4;
    unsigned g = (((a >> 5) & 63) + ((b >> 5) & 63) + ((c >> 5) & 63) + ((d >> 5) & 63) + 2) / 4;
    unsigned bl = ((a & 31) + (b & 31) + (c & 31) + (d & 31) + 2) / 4;
    return (uint16_t)(r << 11 | g << 5 | bl);
}

size_t dl_snap_pack(const uint16_t *fb, int w, uint8_t *out, size_t cap)
{
    int h = w / 2;
    size_t n = 0;
    uint16_t cur = 0;
    unsigned run = 0;
    for (int y = 0; y < h; y++) {
        const uint16_t *r0 = fb + (size_t)(2 * y) * w, *r1 = r0 + w;
        for (int x = 0; x < h; x++) {
            uint16_t p = avg4(r0[2 * x], r0[2 * x + 1], r1[2 * x], r1[2 * x + 1]);
            if (run && (p != cur || run == 255)) {
                if (n + 3 > cap) return 0;
                out[n++] = (uint8_t)run;
                out[n++] = (uint8_t)cur;
                out[n++] = (uint8_t)(cur >> 8);
                run = 0;
            }
            cur = p;
            run++;
        }
    }
    if (run) {
        if (n + 3 > cap) return 0;
        out[n++] = (uint8_t)run;
        out[n++] = (uint8_t)cur;
        out[n++] = (uint8_t)(cur >> 8);
    }
    return n;
}
