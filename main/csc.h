#pragma once
// 蓝牙速度/踏频传感器（CSC，服务 0x1816，特征 CSC Measurement 0x2A5B）的计算。
// 纯 C，不依赖 ESP-IDF，主机上测：test/test_csc.c。
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// 默认轮周长，毫米。700x25C 公路胎约 2105。手机可用设置键 whl 改（csc_calc_t.wheel_mm）。
#define CSC_WHEEL_MM 2105
// 圈数这么久没变就把速度/踏频归零
#define CSC_IDLE_MS 3000

typedef struct {
    bool has_wheel;
    uint32_t wheel_revs;  // 累计轮圈数
    uint16_t wheel_t;     // 最后一圈的时间，1/1024 秒，16 位回绕
    bool has_crank;
    uint16_t crank_revs;  // 累计曲柄圈数，16 位回绕
    uint16_t crank_t;
} csc_meas_t;

bool csc_parse(const uint8_t *p, size_t n, csc_meas_t *m);

typedef struct {
    csc_meas_t last;
    bool have_wheel, have_crank;      // last 里对应部分是否可作基准
    int64_t wheel_ms, crank_ms;       // 圈数最近一次变化时的本地时间
    float speed_kmh, cadence_rpm;
    uint16_t wheel_mm;                // 轮周长，0 = CSC_WHEEL_MM。csc_reset 会清掉，调用方每次喂之前设
} csc_calc_t;

void csc_reset(csc_calc_t *c);
// 喂一次测量。返回这次新走的米数（按圈数差 × 周长），没有就是 0。
float csc_feed(csc_calc_t *c, const csc_meas_t *m, int64_t now_ms);
// 传感器不发通知时也要归零，定时调用。
void csc_tick(csc_calc_t *c, int64_t now_ms);
