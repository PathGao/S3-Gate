#include "pwr.h"
#include <string.h>

bool pwr_parse(const uint8_t *p, size_t n, pwr_meas_t *m)
{
    memset(m, 0, sizeof *m);
    if (n < 4) return false;
    uint16_t flags = p[0] | p[1] << 8;
    m->power_w = (int16_t)(p[2] | p[3] << 8);
    if (m->power_w < 0) m->power_w = 0;
    if (flags & 0x01) {
        if (n < 5) return false;
        int half = p[4];   // 0.5 %
        // 标志位 1 = 平衡参考：1 是左腿，0 是功率计也不知道是哪条腿。按功率计说的走：不知道就不显示左/右
        if ((flags & 0x02) && half > 0 && half < 200) {
            m->has_bal = true;
            m->bal_left = (uint8_t)((half + 1) / 2);
            if (m->bal_left < 1) m->bal_left = 1;
            if (m->bal_left > 99) m->bal_left = 99;
        }
    }
    return true;
}

void pwr_reset(pwr_calc_t *c) { memset(c, 0, sizeof *c); }

void pwr_feed(pwr_calc_t *c, const pwr_meas_t *m, int64_t now)
{
    c->w[c->head] = (int16_t)(m->power_w > 32767 ? 32767 : m->power_w);
    c->ms[c->head] = now;
    c->head = (c->head + 1) % PWR_SAMPLES;
    if (c->n < PWR_SAMPLES) c->n++;
    c->bal = m->has_bal ? m->bal_left : 0;
    c->last_ms = now;
}

int pwr_avg3(const pwr_calc_t *c, int64_t now)
{
    long sum = 0;
    int k = 0;
    for (int i = 0; i < c->n; i++) {
        int j = (c->head - 1 - i + PWR_SAMPLES) % PWR_SAMPLES;
        if (now - c->ms[j] >= PWR_AVG_MS) break;
        sum += c->w[j];
        k++;
    }
    return k ? (int)((sum + k / 2) / k) : 0;
}

uint8_t pwr_bal(const pwr_calc_t *c, int64_t now)
{
    return c->n && now - c->last_ms < PWR_STALE_MS ? c->bal : 0;
}
