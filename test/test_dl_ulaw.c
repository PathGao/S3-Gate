// cc -I components/devlink test/test_dl_ulaw.c components/devlink/dl_ulaw.c -o /tmp/test_dl_ulaw && /tmp/test_dl_ulaw
#include "check.h"
#include "dl_ulaw.h"

// 对照值由 Python 3.9 audioop.lin2ulaw / ulaw2lin 生成（标准 G.711 μ-law）
static const struct { int16_t x; uint8_t u; } ENC[] = {
    {0, 0xFF}, {1, 0xFF}, {-1, 0x7E}, {8, 0xFE}, {-8, 0x7E}, {100, 0xF2}, {-100, 0x72}, {1000, 0xCE},
    {-1000, 0x4E}, {4000, 0xAF}, {-4000, 0x2F}, {8159, 0x9F}, {8160, 0x9F}, {-8159, 0x1F}, {12345, 0x97},
    {-12345, 0x17}, {32124, 0x80}, {32635, 0x80}, {32767, 0x80}, {-32768, 0x00}, {-32636, 0x00},
};
static const struct { uint8_t u; int16_t x; } DEC[] = {
    {0x00, -32124}, {0x0F, -16764}, {0x7F, 0}, {0x80, 32124}, {0x8F, 16764}, {0xFF, 0}, {0x55, -716}, {0xD5, 716},
};

static void test_table(void)
{
    for (unsigned i = 0; i < sizeof ENC / sizeof ENC[0]; i++) {
        CHECK_EQ(dl_ulaw_enc(ENC[i].x), ENC[i].u);
        if (dl_ulaw_enc(ENC[i].x) != ENC[i].u) printf("  x=%d\n", ENC[i].x);
    }
    for (unsigned i = 0; i < sizeof DEC / sizeof DEC[0]; i++) CHECK_EQ(dl_ulaw_dec(DEC[i].u), DEC[i].x);
}

// 编码单调不减（按解码值看）、解码再编码回到原码（0x7F 是负零，编回 0xFF 的同值）
static void test_monotonic_roundtrip(void)
{
    int bad = 0;
    int16_t last = dl_ulaw_dec(dl_ulaw_enc(-32768));
    for (int x = -32768; x <= 32767; x++) {
        int16_t d = dl_ulaw_dec(dl_ulaw_enc((int16_t)x));
        if (d < last) bad++;
        last = d;
    }
    CHECK_EQ(bad, 0);
    for (int u = 0; u < 256; u++) {
        if (u == 0x7F) continue;
        CHECK_EQ(dl_ulaw_enc(dl_ulaw_dec((uint8_t)u)), u);
    }
}

static void test_down2(void)
{
    int16_t in[8] = {100, 100, 100, 100, 1000, -1000, 1000, -1000}, out[4], prev = 0;
    CHECK_EQ(dl_down2(in, 8, &prev, out), 4);
    CHECK_EQ(out[0], 75);    // (0 + 200 + 100) / 4
    CHECK_EQ(out[1], 100);   // 直流不变
    CHECK_EQ(out[2], 275);   // (100 + 2000 - 1000) / 4
    CHECK_EQ(out[3], 0);     // 8 kHz 交替信号滤掉：(-1000 + 2000 - 1000) / 4
    CHECK_EQ(prev, -1000);
    int16_t neg[2] = {-3, -3};
    prev = -3;
    dl_down2(neg, 2, &prev, out);
    CHECK_EQ(out[0], -3);    // 负数对称取整
    int16_t odd[2] = {1, 1}, o2[2] = {-1, -1};
    prev = 0;
    dl_down2(odd, 2, &prev, out);
    CHECK_EQ(out[0], 1);     // 3/4 四舍五入到 1，不是截断成 0
    prev = 0;
    dl_down2(o2, 2, &prev, out);
    CHECK_EQ(out[0], -1);
}

int main(void)
{
    RUN(test_table);
    RUN(test_monotonic_roundtrip);
    RUN(test_down2);
    return DONE();
}
