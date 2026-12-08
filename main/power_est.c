#include "power_est.h"
#include <math.h>

float power_est(float v, float grade_pct, float accel, float m, float cda, float crr)
{
    if (!(v > 0)) return 0;
    float g = isnan(grade_pct) ? 0 : grade_pct / 100;
    float th = atanf(g);
    float f = m * 9.81f * (crr * cosf(th) + sinf(th)) + 0.5f * POWER_EST_RHO * cda * v * v + m * accel;
    float p = f * v / POWER_EST_EFF;
    return p > 0 ? p : 0;
}
