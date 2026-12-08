#include "dl_frame.h"
#include <string.h>

size_t dl_frame_cap(int mtu) { return mtu > 3 + DL_HDR ? (size_t)(mtu - 3 - DL_HDR) : 0; }

size_t dl_frame_put(uint8_t *out, uint8_t type, uint16_t seq, const void *payload, size_t n)
{
    out[0] = DL_MAGIC;
    out[1] = type;
    out[2] = (uint8_t)seq;
    out[3] = (uint8_t)(seq >> 8);
    if (n) memcpy(out + DL_HDR, payload, n);
    return DL_HDR + n;
}

void dl_pace_init(dl_pace_t *p, int64_t now) { *p = (dl_pace_t){.milli = (int64_t)DL_BURST * 1000, .last_ms = now}; }

bool dl_pace_take(dl_pace_t *p, int64_t now, size_t len, bool low, bool map_busy)
{
    if (now > p->last_ms) {
        p->milli += (now - p->last_ms) * DL_RATE;
        if (p->milli > (int64_t)DL_BURST * 1000) p->milli = (int64_t)DL_BURST * 1000;
        p->last_ms = now;
    }
    if (low && map_busy) return false;
    int64_t need = (int64_t)(len + (low ? DL_RESERVE : 0)) * 1000;
    if (p->milli < need) return false;
    p->milli -= (int64_t)len * 1000;
    return true;
}

void dl_pace_refund(dl_pace_t *p, size_t len) { p->milli += (int64_t)len * 1000; }
