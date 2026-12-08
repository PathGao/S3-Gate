#include "onboard.h"
#include <math.h>

float onboard_chip_c(uint8_t lo, uint8_t hi)
{
    return (int16_t)(lo | hi << 8) / 256.0f;
}

int onboard_cabin_c(float chip_c, int off_x10)
{
    return (int)lroundf(chip_c - off_x10 / 10.0f);
}

int onboard_cpu_pct(uint32_t idle_sum, uint32_t wall, int cores)
{
    if (!wall || cores < 1) return -1;
    uint64_t total = (uint64_t)wall * (uint32_t)cores;
    if (idle_sum >= total) return 0;
    int busy = (int)(((total - idle_sum) * 100 + total / 2) / total);
    return busy > 100 ? 100 : busy;
}
