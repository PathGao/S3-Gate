#include "dl_ulaw.h"

#define ULAW_BIAS 0x84   // 加偏置让每段的起点对齐 2 的幂
#define ULAW_CLIP 8159   // 14 位幅度上限

static const int16_t SEG_END[8] = {0x3F, 0x7F, 0xFF, 0x1FF, 0x3FF, 0x7FF, 0xFFF, 0x1FFF};

uint8_t dl_ulaw_enc(int16_t x)
{
    int v = x >> 2;   // 算术右移：16 位 → 14 位
    uint8_t mask;
    if (v < 0) {
        v = -v;
        mask = 0x7F;
    } else {
        mask = 0xFF;
    }
    if (v > ULAW_CLIP) v = ULAW_CLIP;
    v += ULAW_BIAS >> 2;
    int seg = 0;
    while (seg < 8 && v > SEG_END[seg]) seg++;
    if (seg >= 8) return (uint8_t)(0x7F ^ mask);
    uint8_t u = (uint8_t)((seg << 4) | ((v >> (seg + 1)) & 0xF));
    return (uint8_t)(u ^ mask);
}

int16_t dl_ulaw_dec(uint8_t u)
{
    u = (uint8_t)~u;
    int t = ((u & 0x0F) << 3) + ULAW_BIAS;
    t <<= (u & 0x70) >> 4;
    return (int16_t)((u & 0x80) ? (ULAW_BIAS - t) : (t - ULAW_BIAS));
}

size_t dl_down2(const int16_t *in, size_t n, int16_t *prev, int16_t *out)
{
    size_t k = 0;
    for (size_t i = 0; i + 1 < n; i += 2) {
        int32_t s = (int32_t)*prev + 2 * (int32_t)in[i] + (int32_t)in[i + 1];
        out[k++] = (int16_t)(s >= 0 ? (s + 2) >> 2 : -((-s + 2) >> 2));
        *prev = in[i + 1];
    }
    return k;
}
