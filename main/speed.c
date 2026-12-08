#include "speed.h"

speed_src_t speed_pick(const speed_in_t in[4], int64_t now_ms)
{
    static const speed_src_t order[] = {SPD_CSC, SPD_OBD, SPD_PHONE};
    static const int64_t timeout[] = {
        [SPD_CSC] = SPEED_CSC_TIMEOUT_MS,
        [SPD_OBD] = SPEED_OBD_TIMEOUT_MS,
        [SPD_PHONE] = SPEED_PHONE_TIMEOUT_MS,
    };
    for (int i = 0; i < 3; i++) {
        speed_src_t s = order[i];
        if (in[s].valid && now_ms - in[s].ms < timeout[s]) return s;
    }
    return SPD_NONE;
}
