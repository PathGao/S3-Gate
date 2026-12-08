#pragma once
// 功率计（BLE Cycling Power 服务 0x1818，特征 Cycling Power Measurement 0x2A63）的解析和 3 秒平均。
// 纯 C，不依赖 ESP-IDF，主机上测：test/test_pwr.c。连接本身在 ble.c（按 #SB 绑定的 MAC 连）。
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PWR_AVG_MS 3000     // 表盘的「3 秒功率」
#define PWR_STALE_MS 3000   // 这么久没有新测量，功率按 0 算（功率计停发通常是不踩了）

typedef struct {
    int power_w;            // 瞬时功率
    bool has_bal;           // 带踏板功率平衡
    uint8_t bal_left;       // 左腿 %（1..99）
} pwr_meas_t;

// 解析一条测量：flags u16、瞬时功率 s16，flags 位 0 有平衡（u8，单位 0.5 %），位 1 = 平衡是左腿的。
// 位 1 没置（参考未知）时也按左腿算，实机核对（docs 记在 android/docs/B3.md「要真机验」）
bool pwr_parse(const uint8_t *p, size_t n, pwr_meas_t *m);

#define PWR_SAMPLES 8
typedef struct {
    int16_t w[PWR_SAMPLES];
    int64_t ms[PWR_SAMPLES];
    int n, head;
    uint8_t bal;            // 最近一条的左腿 %，0 = 没有
    int64_t last_ms;
} pwr_calc_t;

void pwr_reset(pwr_calc_t *c);
void pwr_feed(pwr_calc_t *c, const pwr_meas_t *m, int64_t now_ms);
// 最近 3 秒的平均功率（W，四舍五入）。3 秒内没有测量返回 0
int pwr_avg3(const pwr_calc_t *c, int64_t now_ms);
// 左腿 %，过期或没有返回 0
uint8_t pwr_bal(const pwr_calc_t *c, int64_t now_ms);
