#include "gforce.h"
#include <math.h>

// 装车后实测方向不对就改这里：把算出的（横向，纵向）在水平面里顺时针转这么多度。
// 0 = 默认；180 = 前后、左右都反了；90 / -90 = 横纵对调（平放且屏幕上方没朝车头时）。
// 校法：车停稳后用力踩一脚油门，红点该往上（纵向为正）；向右转弯，红点该往右（横向为正）。
// 装车实测步骤见 docs/imu-road-test.md 的 G1。芯片轴 → 屏幕轴的映射在 main.c 的 chip_to_screen。
#define G_YAW_DEG   0

#define TAU_S       0.2f   // 一阶低通的时间常数（截止约 0.8 Hz，去发动机振动、路面颠簸）
#define STILL_TOL   0.03f  // 平滑读数变化不超过这么多 g 算没动
#define STILL_S     2.0f   // 停稳这么久才取 / 更新重力基准
#define NORM_TOL    0.02f  // 合力偏离 1g 超过这么多说明有持续加速度（约 0.2g 以上的稳定弯道），不当重力
#define TRACK_TAU_S 10.0f  // 停稳时基准慢慢跟上的时间常数
#define REMOUNT_G   0.2f   // 停稳读数离基准这么远（约 11°）说明装车角度改了，直接重取
#define FLAT_MIN    0.2f   // 屏幕法线离竖直不到约 11.5° 算平放，改用屏幕上方当车头

static float dot3(const float a[3], const float b[3])
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void cross3(const float a[3], const float b[3], float out[3])
{
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

static bool unit3(float v[3])
{
    float n = sqrtf(dot3(v, v));
    if (n < 1e-6f) return false;
    for (int i = 0; i < 3; i++) v[i] /= n;
    return true;
}

void gforce_reset(gforce_t *s)
{
    *s = (gforce_t){0};
}

bool gforce_step(gforce_t *s, float gx, float gy, float gz, float dt, float *lat, float *lon)
{
    const float v[3] = {gx, gy, gz};
    if (!s->primed) {
        for (int i = 0; i < 3; i++) s->lp[i] = s->ref[i] = v[i];
        s->primed = true;
    }
    float k = dt / (TAU_S + dt);
    for (int i = 0; i < 3; i++) s->lp[i] += k * (v[i] - s->lp[i]);

    // 停稳检测
    float d[3] = {s->lp[0] - s->ref[0], s->lp[1] - s->ref[1], s->lp[2] - s->ref[2]};
    if (sqrtf(dot3(d, d)) > STILL_TOL) {
        for (int i = 0; i < 3; i++) s->ref[i] = s->lp[i];
        s->still_s = 0;
    } else {
        s->still_s += dt;
    }
    float norm = sqrtf(dot3(s->lp, s->lp));
    if (s->still_s >= STILL_S && fabsf(norm - 1.0f) <= NORM_TOL) {
        float e[3] = {s->lp[0] - s->g0[0], s->lp[1] - s->g0[1], s->lp[2] - s->g0[2]};
        if (!s->has_g0 || sqrtf(dot3(e, e)) > REMOUNT_G) {
            for (int i = 0; i < 3; i++) s->g0[i] = s->lp[i];
            s->has_g0 = true;
        } else {
            float kt = dt / (TRACK_TAU_S + dt);
            for (int i = 0; i < 3; i++) s->g0[i] += kt * e[i];
        }
    }
    if (!s->has_g0) return false;

    // 读数是「重力 - 车的加速度」，所以加速度 = 基准 - 读数
    float a[3] = {s->g0[0] - s->lp[0], s->g0[1] - s->lp[1], s->g0[2] - s->lp[2]};
    float down[3] = {s->g0[0], s->g0[1], s->g0[2]};
    if (!unit3(down)) return false;

    // 横向轴：重力 × 屏幕法线 = 屏幕上的水平线，向右为正。纵向轴：横向 × 重力。
    // 竖直摆正时 down = (0,1,0)，right = (1,0,0)，fwd = (0,0,1)，即垂直屏幕往里。
    static const float into[3] = {0, 0, 1}, up[3] = {0, -1, 0};
    float right[3], fwd[3];
    cross3(down, into, right);
    if (sqrtf(dot3(right, right)) >= FLAT_MIN) {
        unit3(right);
        cross3(right, down, fwd);
    } else {
        // 平放：屏幕上方投影到水平面当车头
        float u = dot3(up, down);
        for (int i = 0; i < 3; i++) fwd[i] = up[i] - u * down[i];
        if (!unit3(fwd)) return false;
        cross3(down, fwd, right);
    }

    float x = dot3(a, right), y = dot3(a, fwd);
    const float r = G_YAW_DEG * 3.14159265f / 180.0f;
    *lat = x * cosf(r) + y * sinf(r);
    *lon = -x * sinf(r) + y * cosf(r);
    return true;
}
