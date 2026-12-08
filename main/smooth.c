#include "smooth.h"
#include <math.h>
#include <string.h>

void smooth_reset(smooth_t *s)
{
    memset(s, 0, sizeof *s);
}

void smooth_tick(smooth_t *s, bool speed_ok, float kmh, bool has_g, float g_lat, float g_lon, int *pct, int *min)
{
    if (s->started) s->trip_s++;
    if (has_g && speed_ok && kmh > SMOOTH_MOVING_KMH) {
        s->started = true;
        s->judged_s++;
        if (sqrtf(g_lat * g_lat + g_lon * g_lon) < SMOOTH_CALM_G) s->calm_s++;
    }
    if (!has_g || !s->judged_s) {
        *pct = *min = -1;
        return;
    }
    *pct = (int)((s->calm_s * 200 + s->judged_s) / (2 * s->judged_s));
    *min = (int)(s->trip_s / 60);
}
