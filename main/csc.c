#include "csc.h"
#include <string.h>

// 事件时间是 16 位、1/1024 秒，64 秒回绕一次。两次变化隔得比这久就算不准，只重设基准。
#define WRAP_MS 60000
// 一次测量里圈数跳太多：传感器换电池清零或丢了很多包，重设基准不算数
#define MAX_WHEEL_STEP 100
#define MAX_CRANK_STEP 50

static uint16_t rd16(const uint8_t *p) { return p[0] | p[1] << 8; }

bool csc_parse(const uint8_t *p, size_t n, csc_meas_t *m)
{
    memset(m, 0, sizeof(*m));
    if (n < 1) return false;
    uint8_t flags = p[0];
    size_t i = 1;
    if (flags & 0x01) {
        if (n < i + 6) return false;
        m->has_wheel = true;
        m->wheel_revs = rd16(p + i) | (uint32_t)rd16(p + i + 2) << 16;
        m->wheel_t = rd16(p + i + 4);
        i += 6;
    }
    if (flags & 0x02) {
        if (n < i + 4) return false;
        m->has_crank = true;
        m->crank_revs = rd16(p + i);
        m->crank_t = rd16(p + i + 2);
    }
    return m->has_wheel || m->has_crank;
}

void csc_reset(csc_calc_t *c)
{
    memset(c, 0, sizeof(*c));
}

float csc_feed(csc_calc_t *c, const csc_meas_t *m, int64_t now_ms)
{
    float meters = 0;
    if (m->has_wheel) {
        uint32_t dr = m->wheel_revs - c->last.wheel_revs;  // 无符号相减处理回绕
        uint16_t dt = m->wheel_t - c->last.wheel_t;
        if (!c->have_wheel || dr > MAX_WHEEL_STEP) {
            c->have_wheel = true;
            c->wheel_ms = now_ms;
        } else if (dr > 0) {
            meters = dr * ((c->wheel_mm ? c->wheel_mm : CSC_WHEEL_MM) / 1000.0f);
            if (dt > 0 && now_ms - c->wheel_ms < WRAP_MS)
                c->speed_kmh = meters / (dt / 1024.0f) * 3.6f;
            c->wheel_ms = now_ms;
        }
        c->last.wheel_revs = m->wheel_revs;
        c->last.wheel_t = m->wheel_t;
    }
    if (m->has_crank) {
        uint16_t dr = m->crank_revs - c->last.crank_revs;
        uint16_t dt = m->crank_t - c->last.crank_t;
        if (!c->have_crank || dr > MAX_CRANK_STEP) {
            c->have_crank = true;
            c->crank_ms = now_ms;
        } else if (dr > 0) {
            if (dt > 0 && now_ms - c->crank_ms < WRAP_MS)
                c->cadence_rpm = dr / (dt / 1024.0f) * 60.0f;
            c->crank_ms = now_ms;
        }
        c->last.crank_revs = m->crank_revs;
        c->last.crank_t = m->crank_t;
    }
    csc_tick(c, now_ms);
    return meters;
}

void csc_tick(csc_calc_t *c, int64_t now_ms)
{
    if (now_ms - c->wheel_ms >= CSC_IDLE_MS) c->speed_kmh = 0;
    if (now_ms - c->crank_ms >= CSC_IDLE_MS) c->cadence_rpm = 0;
}
