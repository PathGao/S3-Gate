#include "speed_hist.h"

void speed_hist_reset(speed_hist_t *h)
{
    for (int i = 0; i < SPEED_HIST_N; i++) {
        h->b[i].slot = -1;
        h->b[i].max = h->b[i].sum = 0;
        h->b[i].n = 0;
    }
}

// 现在这一格；换了时间编号就清掉旧内容
static int cur(speed_hist_t *h, int64_t now_ms)
{
    int64_t slot = now_ms / SPEED_HIST_MS;
    int i = (int)(slot % SPEED_HIST_N);
    if (h->b[i].slot != slot) {
        h->b[i].slot = slot;
        h->b[i].max = h->b[i].sum = 0;
        h->b[i].n = 0;
    }
    return i;
}

void speed_hist_add(speed_hist_t *h, float kmh, int64_t now_ms)
{
    if (now_ms < 0) return;
    int i = cur(h, now_ms);
    if (kmh > h->b[i].max) h->b[i].max = kmh;
    h->b[i].sum += kmh;
    if (h->b[i].n < 0xFFFF) h->b[i].n++;
}

void speed_hist_peak(speed_hist_t *h, float kmh, int64_t now_ms)
{
    if (now_ms < 0) return;
    int i = cur(h, now_ms);
    if (kmh > h->b[i].max) h->b[i].max = kmh;
}

bool speed_hist_at(const speed_hist_t *h, int64_t now_ms, int age, float *avg, float *max)
{
    int64_t slot = now_ms / SPEED_HIST_MS - age;
    if (slot < 0 || age < 0 || age >= SPEED_HIST_N) return false;
    int i = (int)(slot % SPEED_HIST_N);
    if (h->b[i].slot != slot || h->b[i].n == 0) return false;
    *avg = h->b[i].sum / h->b[i].n;
    if (max) *max = h->b[i].max;
    return true;
}

bool speed_hist_stats(const speed_hist_t *h, int64_t now_ms, float *max, float *avg)
{
    int64_t now = now_ms / SPEED_HIST_MS;
    float vmax = 0, sum = 0;
    int n = 0;
    for (int i = 0; i < SPEED_HIST_N; i++) {
        if (h->b[i].slot < 0 || h->b[i].slot > now || now - h->b[i].slot >= SPEED_HIST_N || h->b[i].n == 0) continue;
        if (h->b[i].max > vmax) vmax = h->b[i].max;
        sum += h->b[i].sum;
        n += h->b[i].n;
    }
    if (n == 0) return false;
    *max = vmax;
    *avg = sum / n;
    return true;
}
