#include "junc.h"

int junc_permille(junc_t *j, bool nav, char dir, int dist_m)
{
    if (!nav || dist_m < 0) {
        j->on = false;
        return -1;
    }
    if (!j->on || dir != j->dir || dist_m > j->last_m + JUNC_JUMP_M) {
        j->on = true;
        j->dir = dir;
        j->start_m = dist_m < JUNC_CAP_M ? dist_m : JUNC_CAP_M;
    }
    j->last_m = dist_m;
    if (j->start_m <= 0 || dist_m <= 0) return 1000;   // 刚换上就在路口
    if (dist_m >= j->start_m) return 0;                 // 还在上限外，或小幅回跳
    return (int)((long long)(j->start_m - dist_m) * 1000 / j->start_m);
}
