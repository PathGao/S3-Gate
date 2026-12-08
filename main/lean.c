#include "lean.h"
#include <math.h>

#define TAU_LP_S    0.1f   // 重力读数平滑时间常数
#define LEAN_TAU_S  1.0f   // 积分值向参考值靠的时间常数：越大越信陀螺仪
#define STILL_TOL   0.02f  // 平滑读数变化不超过这么多 g 算没动
#define STILL_GYRO  3.0f   // 而且减掉零偏后角速度小于这么多度/秒
#define STILL_S     1.0f   // 停稳这么久才估零偏、重定装车方向
#define BIAS_TAU_S  2.0f   // 零偏跟踪时间常数
#define MIN_XY_G    0.5f   // 屏幕面内重力太小（接近平放）时横向轴不可信
#define TURN_MIN    5.0f   // 绕车身竖直轴转得比这快（度/秒）才算在过弯，用转向角速度当参考
#define LEAN_MAX    70.0f  // 参考值的上限：摩托实际能到的倾角不超过这个

#define RAD 0.017453293f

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

void lean_reset(lean_t *s)
{
    *s = (lean_t){0};
    s->quad = -1;
}

// 重力在屏幕面内的方向吸到最近的 90°：设备顺时针转了 θ，屏幕坐标里的重力是 (sinθ, cosθ)（同 level.c）
static int quad_of(const float g[3])
{
    int q = (int)lroundf(atan2f(g[0], g[1]) / (90.0f * RAD));
    return ((q % 4) + 4) % 4;
}

bool lean_step(lean_t *s, const float g[3], const float w[3], float dt, float *deg)
{
    if (!s->primed) {
        for (int i = 0; i < 3; i++) s->lp[i] = s->ref[i] = g[i];
    }
    float k = dt / (TAU_LP_S + dt);
    for (int i = 0; i < 3; i++) s->lp[i] += k * (g[i] - s->lp[i]);
    if (sqrtf(s->lp[0] * s->lp[0] + s->lp[1] * s->lp[1]) < MIN_XY_G) return false;

    float wc[3] = {w[0] - s->bias[0], w[1] - s->bias[1], w[2] - s->bias[2]};

    // 停稳：读数不动、也不在转
    float d0[3] = {s->lp[0] - s->ref[0], s->lp[1] - s->ref[1], s->lp[2] - s->ref[2]};
    if (sqrtf(dot3(d0, d0)) > STILL_TOL || sqrtf(dot3(wc, wc)) > STILL_GYRO) {
        for (int i = 0; i < 3; i++) s->ref[i] = s->lp[i];
        s->still_s = 0;
    } else {
        s->still_s += dt;
    }
    if (s->quad < 0 || s->still_s >= STILL_S) s->quad = quad_of(s->lp);
    if (s->still_s >= STILL_S) {
        float kb = dt / (BIAS_TAU_S + dt);
        for (int i = 0; i < 3; i++) s->bias[i] += kb * (w[i] - s->bias[i]);
    }

    // 车身坐标：r 横向向右（屏幕里的水平线），d 车身竖直向下（重力去掉横向那份，含装车俯仰），f = r × d 车头方向
    float th = s->quad * 90.0f * RAD;
    float r[3] = {cosf(th), -sinf(th), 0};
    float gr = dot3(s->lp, r);
    float d[3] = {s->lp[0] - gr * r[0], s->lp[1] - gr * r[1], s->lp[2] - gr * r[2]};
    float n = sqrtf(dot3(d, d));
    if (n < 0.3f) return false;
    for (int i = 0; i < 3; i++) d[i] /= n;
    float f[3];
    cross3(r, d, f);

    // 加速度计的倾角：右倾时车身横向轴往下，重力在 r 上的分量为正
    float acc = atan2f(gr, n) / RAD;
    if (!s->primed) {
        s->lean = acc;
        s->primed = true;
    }

    // 陀螺仪积分：绕车头方向的角速度就是倾角变化率
    s->lean += dot3(wc, f) * dt;

    // 参考值：过弯时用转向角速度的两份之比，否则用加速度计
    float wd = dot3(wc, d), wr = dot3(wc, r), ref = acc;
    if (fabsf(wd) >= TURN_MIN) {
        ref = atanf(wr / wd) / RAD;
        if (ref > LEAN_MAX) ref = LEAN_MAX;
        if (ref < -LEAN_MAX) ref = -LEAN_MAX;
    }
    s->lean += dt / (LEAN_TAU_S + dt) * (ref - s->lean);
    if (s->lean > 90) s->lean = 90;
    if (s->lean < -90) s->lean = -90;
    *deg = s->lean;
    return true;
}
