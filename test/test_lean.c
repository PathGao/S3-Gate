// 主机上跑：cc -I main test/test_lean.c main/lean.c -lm -o /tmp/test_lean && /tmp/test_lean
#include <math.h>
#include "check.h"
#include "lean.h"

#define DT 0.02f
#define RAD 0.017453293f

// 装车：屏幕顺时针转 quad×90°，屏幕往后仰 pitch 度。算出车身三根轴在屏幕坐标里的方向
typedef struct { float r[3], d[3], f[3]; } mount_t;

static mount_t mount(int quad, float pitch)
{
    mount_t m;
    float th = quad * 90 * RAD, p = pitch * RAD;
    float r[3] = {cosf(th), -sinf(th), 0}, d[3] = {sinf(th) * cosf(p), cosf(th) * cosf(p), sinf(p)};
    for (int i = 0; i < 3; i++) m.r[i] = r[i], m.d[i] = d[i];
    m.f[0] = r[1] * d[2] - r[2] * d[1];
    m.f[1] = r[2] * d[0] - r[0] * d[2];
    m.f[2] = r[0] * d[1] - r[1] * d[0];
    return m;
}

// 一帧传感器读数。phi 倾角，roll 倾角变化率，yaw 绕铅垂线的转向角速度（度/秒，右转为正），
// coord：稳定过弯，加速度计读到的合力沿车身向下（离心力抵掉了重力的横向分量）
static float feed(lean_t *s, const mount_t *m, float phi, float roll, float yaw, bool coord, const float bias[3],
                  bool *ok)
{
    float c = cosf(phi * RAD), sn = sinf(phi * RAD), g[3], w[3];
    for (int i = 0; i < 3; i++) {
        g[i] = coord ? m->d[i] / c : c * m->d[i] + sn * m->r[i];
        w[i] = roll * m->f[i] + yaw * (c * m->d[i] + sn * m->r[i]) + (bias ? bias[i] : 0);
    }
    float deg = NAN;
    *ok = lean_step(s, g, w, DT, &deg);
    return deg;
}

static void hold(lean_t *s, const mount_t *m, float phi, float yaw, bool coord, const float *bias, float sec,
                 float *out, bool *ok)
{
    for (int i = 0; i < (int)(sec / DT); i++) *out = feed(s, m, phi, 0, yaw, coord, bias, ok);
}

static void upright(void)
{
    lean_t s;
    lean_reset(&s);
    mount_t m = mount(0, 20);
    float deg;
    bool ok;
    hold(&s, &m, 0, 0, false, NULL, 2, &deg, &ok);
    CHECK(ok);
    CHECK_NEAR(deg, 0, 0.5);
}

// 停在边撑上（左倾 12°）开机：零点来自装车几何，读到真倾角
static void side_stand(void)
{
    for (int q = 0; q < 4; q++) {
        lean_t s;
        lean_reset(&s);
        mount_t m = mount(q, 15);
        float deg;
        bool ok;
        hold(&s, &m, -12, 0, false, NULL, 3, &deg, &ok);
        CHECK(ok);
        CHECK_NEAR(deg, -12, 0.5);
    }
}

// 稳定过弯：右倾 35°、转向 20°/s。加速度计以为是立直的，靠陀螺仪积分和转向角速度维持倾角
static void steady_turn(void)
{
    lean_t s;
    lean_reset(&s);
    mount_t m = mount(0, 20);
    float deg;
    bool ok;
    hold(&s, &m, 0, 0, false, NULL, 2, &deg, &ok);
    // 1 秒内倾进去：倾角每秒 35°，转向角速度跟着倾角涨
    for (int i = 0; i < 50; i++) {
        float phi = 35.0f * (i + 1) / 50;
        deg = feed(&s, &m, phi, 35, 20 * phi / 35, true, NULL, &ok);
    }
    CHECK_NEAR(deg, 35, 4);
    hold(&s, &m, 35, 20, true, NULL, 10, &deg, &ok);
    CHECK_NEAR(deg, 35, 1);
    // 左弯同理
    for (int i = 0; i < 100; i++) {
        float phi = 35 - 70.0f * (i + 1) / 100;
        deg = feed(&s, &m, phi, -35, 20 * phi / 35, true, NULL, &ok);
    }
    hold(&s, &m, -35, -20, true, NULL, 10, &deg, &ok);
    CHECK_NEAR(deg, -35, 1);
    // 出弯回到直线
    for (int i = 0; i < 50; i++) {
        float phi = -35 + 35.0f * (i + 1) / 50;
        deg = feed(&s, &m, phi, 35, 20 * phi / 35, true, NULL, &ok);
    }
    hold(&s, &m, 0, 0, false, NULL, 3, &deg, &ok);
    CHECK_NEAR(deg, 0, 0.5);
}

// 只用加速度计会怎样：同一个稳定过弯，加速度计给的是 0。证明上面的 35° 不是加速度计给的
static void accel_alone_misses_turn(void)
{
    lean_t s;
    lean_reset(&s);
    mount_t m = mount(0, 20);
    float deg;
    bool ok;
    // 一开机就在弯里、陀螺仪没有倾进去的过程：只有转向角速度能给出倾角
    hold(&s, &m, 30, 20, true, NULL, 8, &deg, &ok);
    CHECK_NEAR(deg, 30, 1);
    // 转向角速度太小（不到 5°/s）时只剩加速度计，读回立直
    lean_reset(&s);
    hold(&s, &m, 30, 2, true, NULL, 8, &deg, &ok);
    CHECK_NEAR(deg, 0, 1);
}

// 陀螺仪零偏：停稳时估掉，不会越积越歪
static void gyro_bias(void)
{
    lean_t s;
    lean_reset(&s);
    mount_t m = mount(1, 20);
    const float bias[3] = {1.5f, -1.0f, 2.0f};
    float deg;
    bool ok;
    hold(&s, &m, 0, 0, false, bias, 30, &deg, &ok);
    CHECK_NEAR(deg, 0, 0.3);
    CHECK_NEAR(s.bias[0], 1.5, 0.1);
    CHECK_NEAR(s.bias[2], 2.0, 0.1);
}

// 平放（屏幕朝天）：横向轴定不了，不给倾角
static void flat(void)
{
    lean_t s;
    lean_reset(&s);
    float g[3] = {0, 0.1f, 1}, w[3] = {0}, deg;
    bool ok = false;
    for (int i = 0; i < 100; i++) ok = lean_step(&s, g, w, DT, &deg);
    CHECK(!ok);
}

int main(void)
{
    RUN(upright);
    RUN(side_stand);
    RUN(steady_turn);
    RUN(accel_alone_misses_turn);
    RUN(gyro_bias);
    RUN(flat);
    return DONE();
}
