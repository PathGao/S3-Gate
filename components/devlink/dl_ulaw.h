#pragma once
// 录音的编码：16 kHz 降到 8 kHz，再编成 G.711 μ-law（每样本 1 字节）。纯函数，主机上测 test/test_dl_ulaw.c。
#include <stddef.h>
#include <stdint.h>

// 一个 16 位线性样本编成 μ-law。算法同 Sun 的 g711.c（先右移 2 位成 14 位，再按 8 段折线量化），
// 结果和 Python audioop.lin2ulaw 逐值相同。
uint8_t dl_ulaw_enc(int16_t x);
// μ-law 解回 16 位线性（测试和对照用）
int16_t dl_ulaw_dec(uint8_t u);

// 2:1 降采样：每两个输入出一个，先过 [1 2 1]/4 低通（8 kHz 处为零，4 kHz 处衰减一半），够听清人声。
// *prev 是上一对的第二个样本，开录时清零。n 必须是偶数，out 至少 n/2 个。返回写了几个。
size_t dl_down2(const int16_t *in, size_t n, int16_t *prev, int16_t *out);
