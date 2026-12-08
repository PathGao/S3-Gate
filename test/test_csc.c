// 主机上跑：cc -I main test/test_csc.c main/csc.c -lm -o /tmp/t && /tmp/t
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "csc.h"

static int near(float a, float b, float tol) { return fabsf(a - b) <= tol; }

static csc_meas_t wheel(uint32_t revs, uint16_t t)
{
    csc_meas_t m = {.has_wheel = true, .wheel_revs = revs, .wheel_t = t};
    return m;
}

int main(void)
{
    // 解析：轮 + 曲柄，小端
    const uint8_t raw[] = {0x03, 0x10, 0x00, 0x00, 0x00, 0x00, 0x04, 0x05, 0x00, 0x00, 0x08};
    csc_meas_t m;
    assert(csc_parse(raw, sizeof raw, &m));
    assert(m.has_wheel && m.wheel_revs == 16 && m.wheel_t == 1024);
    assert(m.has_crank && m.crank_revs == 5 && m.crank_t == 2048);
    // 只有曲柄
    const uint8_t crank_only[] = {0x02, 0x05, 0x00, 0x00, 0x04};
    assert(csc_parse(crank_only, sizeof crank_only, &m) && !m.has_wheel && m.crank_revs == 5);
    // 长度不够
    assert(!csc_parse(raw, 5, &m));
    assert(!csc_parse(raw, 0, &m));

    csc_calc_t c;
    csc_reset(&c);
    float km_per_rev = CSC_WHEEL_MM / 1e6f;

    // 第一次只做基准
    m = wheel(100, 0);
    assert(csc_feed(&c, &m, 0) == 0 && c.speed_kmh == 0);
    // 1 秒 4 圈：4 × 2.105 m/s = 30.3 km/h
    m = wheel(104, 1024);
    float d = csc_feed(&c, &m, 1000);
    assert(near(d, 4 * CSC_WHEEL_MM / 1000.0f, 1e-3f));
    assert(near(c.speed_kmh, 4 * km_per_rev * 3600, 0.1f));

    // 事件时间 16 位回绕：从 65000 到 (65000+1024)&0xFFFF
    csc_reset(&c);
    m = wheel(0, 65000);
    csc_feed(&c, &m, 0);
    m = wheel(4, (uint16_t)(65000 + 1024));
    csc_feed(&c, &m, 1000);
    assert(near(c.speed_kmh, 4 * km_per_rev * 3600, 0.1f));

    // 圈数 32 位回绕
    csc_reset(&c);
    m = wheel(0xFFFFFFFE, 0);
    csc_feed(&c, &m, 0);
    m = wheel(2, 1024);
    assert(near(csc_feed(&c, &m, 1000), 4 * CSC_WHEEL_MM / 1000.0f, 1e-3f));

    // 曲柄 16 位回绕，踏频：1 秒 1.5 圈 = 90 rpm
    csc_reset(&c);
    csc_meas_t k = {.has_crank = true, .crank_revs = 65535, .crank_t = 0};
    csc_feed(&c, &k, 0);
    k.crank_revs = 2;  // 回绕后 +3
    k.crank_t = 2048;  // 2 秒
    csc_feed(&c, &k, 2000);
    assert(near(c.cadence_rpm, 90, 0.1f));

    // 无新数据：通知照来但圈数不变，3 秒内保持，之后归零
    csc_reset(&c);
    m = wheel(0, 0);
    csc_feed(&c, &m, 0);
    m = wheel(4, 1024);
    csc_feed(&c, &m, 1000);
    float v = c.speed_kmh;
    csc_feed(&c, &m, 2000);
    assert(c.speed_kmh == v);
    csc_feed(&c, &m, 4000);
    assert(c.speed_kmh == 0);
    // 传感器根本不发通知：靠定时 tick 归零
    csc_reset(&c);
    k.crank_revs = 0; k.crank_t = 0;
    csc_feed(&c, &k, 0);
    k.crank_revs = 1; k.crank_t = 683;  // 约 90 rpm
    csc_feed(&c, &k, 700);
    assert(c.cadence_rpm > 80);
    csc_tick(&c, 3000);
    assert(c.cadence_rpm > 80);
    csc_tick(&c, 3700);
    assert(c.cadence_rpm == 0);

    // 圈数跳太多（传感器清零）：不算距离，重设基准
    csc_reset(&c);
    m = wheel(5000, 0);
    csc_feed(&c, &m, 0);
    m = wheel(3, 1024);
    assert(csc_feed(&c, &m, 1000) == 0);
    m = wheel(5, 2048);
    assert(near(csc_feed(&c, &m, 2000), 2 * CSC_WHEEL_MM / 1000.0f, 1e-3f));

    puts("test_csc ok");
    return 0;
}
