#include "hr.h"

bool hr_parse(const uint8_t *p, size_t n, int *bpm)
{
    if (n < 2) return false;
    int v;
    if (p[0] & 0x01) {
        if (n < 3) return false;
        v = p[1] | p[2] << 8;
    } else {
        v = p[1];
    }
    if (v <= 0) return false;
    *bpm = v;
    return true;
}

uint8_t hr_zone(int bpm, int hr_max)
{
    if (hr_max <= 0 || bpm <= 0) return 0;
    // 整数比较，避免浮点边界：bpm / hr_max < 0.6 ⇔ 10 * bpm < 6 * hr_max
    int r = 10 * bpm;
    return r < 6 * hr_max ? 1 : r < 7 * hr_max ? 2 : r < 8 * hr_max ? 3 : r < 9 * hr_max ? 4 : 5;
}
