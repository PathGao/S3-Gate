#include "climb_view.h"
#include <math.h>

// 剖面上距第一个点 x 米处的海拔（dm），线性插值
static float height_at(const ride_state_t *s, float x)
{
    float k = x / s->profile_step_m;
    int i = (int)k;
    if (i >= s->profile_n - 1) return (float)s->profile_dm[s->profile_n - 1];
    float t = k - i;
    return s->profile_dm[i] + t * (s->profile_dm[i + 1] - s->profile_dm[i]);
}

float climb_view_grade_ahead(const ride_state_t *s)
{
    if (!climb_view_profile_ok(s) || s->climb_state != 2 || s->climb_done_m < 0) return NAN;
    float len = (float)(s->profile_n - 1) * s->profile_step_m;
    float x = (float)(s->climb_done_m - s->profile_start_m);
    if (x < 0) x = 0;
    float x2 = fminf(x + CLIMB_AHEAD_M, len);
    if (x2 - x < 50) return NAN;
    return (height_at(s, x2) - height_at(s, x)) / 10.0f / (x2 - x) * 100.0f;
}

void climb_view_wheel(ride_state_t *s)
{
    float adv = 0;
    if (s->climb_state == 2 && s->climb_cs_wheel_m >= 0 && s->csc_connected) {
        adv = s->wheel_m - s->climb_cs_wheel_m;
        if (adv < 0) adv = 0;
        if (adv > CLIMB_ADV_MAX_M) adv = CLIMB_ADV_MAX_M;
    }
    int a = (int)lroundf(adv);
    s->climb_done_m = s->climb_cs_done_m < 0 ? -1 : s->climb_cs_done_m + a;
    if (s->climb_cs_left_m < 0) s->climb_left_m = -1;
    else s->climb_left_m = s->climb_cs_left_m > a ? s->climb_cs_left_m - a : 0;
    s->grade_ahead = climb_view_grade_ahead(s);
}
