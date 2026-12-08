#include "level.h"
#include <math.h>
#include <stdlib.h>

#define TAU_S        0.15f // 方向平滑时间常数
#define MIN_XY_G     0.5f  // 屏幕面内重力太小（接近平放）时方向不可信
#define NORM_LO      0.85f // 合力偏离 1g 太多说明在加减速或颠簸
#define NORM_HI      1.15f
#define STILL_TOL    3.0f  // 方向变化不超过这么多度算没动
#define STILL_S      0.5f  // 停稳这么久才更新目标
#define SNAP_DEG     8     // 离 0/90/180/270 不到这么多度就吸过去
#define DEADBAND_DEG 2
#define EASE         0.25f // 每帧走剩余角度的这个比例（20ms 一帧约 0.2 秒到位）

void level_reset(level_t *s)
{
    *s = (level_t){0};
}

static float wrapf(float d)
{
    while (d > 180.0f) d -= 360.0f;
    while (d <= -180.0f) d += 360.0f;
    return d;
}

static int snap(int d)
{
    int q = (int)lroundf(d / 90.0f) * 90;
    return abs(d - q) <= SNAP_DEG ? (int)wrapf((float)q) : d;
}

bool level_step(level_t *s, float gx, float gy, float gz, float dt, int *out_deg)
{
    float xy = sqrtf(gx * gx + gy * gy);
    float norm = sqrtf(xy * xy + gz * gz);
    bool valid = xy >= MIN_XY_G && norm >= NORM_LO && norm <= NORM_HI;

    if (!valid) {
        s->still_s = 0;
    } else {
        // 平滑单位向量而不是角度，避免在 ±180° 处跳变。
        float ux = gx / xy, uy = gy / xy;
        float k = dt / (TAU_S + dt);
        s->fx += k * (ux - s->fx);
        s->fy += k * (uy - s->fy);

        // 设备顺时针转了 θ，屏幕坐标里的重力就是 (sinθ, cosθ)。
        float raw = atan2f(ux, uy) * 180.0f / (float)M_PI;
        if (fabsf(wrapf(raw - s->ref_deg)) > STILL_TOL) {
            s->ref_deg = raw;
            s->still_s = 0;
        } else {
            s->still_s += dt;
        }

        if (s->still_s >= STILL_S) {
            float dev = atan2f(s->fx, s->fy) * 180.0f / (float)M_PI;
            int cand = snap((int)lroundf(wrapf(-dev)));
            if (!s->has_target) {
                s->has_target = true;
                s->target_deg = cand;
                s->out_deg = (float)cand; // 开机第一次直接到位，不转动画
            } else if (abs((int)wrapf((float)(cand - s->target_deg))) >= DEADBAND_DEG) {
                s->target_deg = cand;
            }
        }
    }

    if (!s->has_target) return false;
    float diff = wrapf((float)s->target_deg - s->out_deg);
    s->out_deg = fabsf(diff) < 0.5f ? (float)s->target_deg : wrapf(s->out_deg + diff * EASE);

    int shown = (int)lroundf(s->out_deg);
    if (shown == s->shown_deg) return false;
    s->shown_deg = shown;
    *out_deg = shown;
    return true;
}
