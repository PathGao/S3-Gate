// 主机上跑：cc -I main test/test_gforce.c main/gforce.c -lm -o /tmp/t && /tmp/t
// 覆盖 gforce_step 的三件事：换算（读数 → 横向/纵向 g）、低通滤波、零点校准（停稳取重力基准）。
#include <math.h>
#include "check.h"
#include "gforce.h"

#define DT 0.02f   // 和 main.c 的 level_task 一样 50 Hz

// 屏幕坐标里的重力方向 down、车的加速度（横向 ax 右为正，纵向 ay 前为正，单位 g）→ 加速度计读数。
// 读数 = 重力 - 车的加速度。right/fwd 按 gforce.c 的定义：right = down × 屏幕法线，fwd = right × down。
typedef struct {
    float down[3], right[3], fwd[3];
} mount_t;

static void cross(const float a[3], const float b[3], float o[3])
{
    o[0] = a[1] * b[2] - a[2] * b[1];
    o[1] = a[2] * b[0] - a[0] * b[2];
    o[2] = a[0] * b[1] - a[1] * b[0];
}

static void norm(float v[3])
{
    float n = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    for (int i = 0; i < 3; i++) v[i] /= n;
}

// 竖装，屏幕往后仰 pitch 度（0 = 竖直）
static mount_t upright(float pitch_deg)
{
    float r = pitch_deg * 3.14159265f / 180.0f;
    mount_t m = {.down = {0, cosf(r), sinf(r)}};
    static const float into[3] = {0, 0, 1};
    cross(m.down, into, m.right);
    norm(m.right);
    cross(m.right, m.down, m.fwd);
    return m;
}

static bool feed(gforce_t *s, const mount_t *m, float ax, float ay, float seconds, float *lat, float *lon)
{
    float v[3];
    for (int i = 0; i < 3; i++) v[i] = m->down[i] - ax * m->right[i] - ay * m->fwd[i];
    bool ok = false;
    for (int i = 0; i < (int)lroundf(seconds / DT); i++) ok = gforce_step(s, v[0], v[1], v[2], DT, lat, lon);
    return ok;
}

// 校准：停稳不到 2 秒没有数；停稳 2 秒后出数，静止时读 0
static void test_calibration(void)
{
    gforce_t s;
    gforce_reset(&s);
    float lat = 9, lon = 9;
    mount_t m = upright(0);
    CHECK(!feed(&s, &m, 0, 0, 1.5f, &lat, &lon));
    CHECK(feed(&s, &m, 0, 0, 1.0f, &lat, &lon));
    CHECK_NEAR(lat, 0, 0.005);
    CHECK_NEAR(lon, 0, 0.005);

    // 斜装 25°：基准跟着装车角度走，静止仍读 0
    gforce_reset(&s);
    m = upright(25);
    CHECK(feed(&s, &m, 0, 0, 3, &lat, &lon));
    CHECK_NEAR(lat, 0, 0.005);
    CHECK_NEAR(lon, 0, 0.005);

    // 一开机就在晃（读数一直在变）：不出数
    gforce_reset(&s);
    m = upright(0);
    bool ok = false;
    for (int i = 0; i < 200; i++) {
        float a = (i / 10) % 2 ? 0.2f : -0.2f;
        ok = feed(&s, &m, a, 0, DT, &lat, &lon);
    }
    CHECK(!ok);

    // 开机时车在持续转弯（合力明显大于 1 g）：不拿它当重力
    gforce_reset(&s);
    CHECK(!feed(&s, &m, 0.3f, 0, 5, &lat, &lon));

    // 装车角度改了（转了 30°）：停稳 2 秒后重取，静止回到 0
    gforce_reset(&s);
    feed(&s, &m, 0, 0, 3, &lat, &lon);
    mount_t m2 = upright(30);
    feed(&s, &m2, 0, 0, 3, &lat, &lon);
    CHECK_NEAR(lat, 0, 0.01);
    CHECK_NEAR(lon, 0, 0.01);
}

// 换算：右转（向右的加速度）横向为正，踩油门纵向为正，刹车纵向为负；斜装时一样
static void test_convert(void)
{
    const float pitches[] = {0, 25, -15};
    for (int p = 0; p < 3; p++) {
        gforce_t s;
        gforce_reset(&s);
        float lat, lon;
        mount_t m = upright(pitches[p]);
        feed(&s, &m, 0, 0, 3, &lat, &lon);
        CHECK(feed(&s, &m, 0.3f, 0, 2, &lat, &lon));
        CHECK_NEAR(lat, 0.3, 0.01);
        CHECK_NEAR(lon, 0, 0.01);
        feed(&s, &m, 0, 0.25f, 2, &lat, &lon);
        CHECK_NEAR(lat, 0, 0.01);
        CHECK_NEAR(lon, 0.25, 0.01);
        feed(&s, &m, -0.2f, -0.4f, 2, &lat, &lon);
        CHECK_NEAR(lat, -0.2, 0.01);
        CHECK_NEAR(lon, -0.4, 0.01);
    }

    // 持续 10 秒的稳定弯道：合力大于 1 g，基准不跟着走，横向一直是 0.3
    gforce_t s;
    gforce_reset(&s);
    float lat, lon;
    mount_t m = upright(0);
    feed(&s, &m, 0, 0, 3, &lat, &lon);
    feed(&s, &m, 0.3f, 0, 10, &lat, &lon);
    CHECK_NEAR(lat, 0.3, 0.01);

    // 平放（屏幕朝天）：屏幕上方当车头
    gforce_reset(&s);
    mount_t flat = {{0, 0, 1}, {1, 0, 0}, {0, -1, 0}};
    feed(&s, &flat, 0, 0, 3, &lat, &lon);
    feed(&s, &flat, 0.2f, 0.3f, 2, &lat, &lon);
    CHECK_NEAR(lat, 0.2, 0.01);
    CHECK_NEAR(lon, 0.3, 0.01);
}

// 滤波：一阶低通，时间常数 0.2 秒。阶跃后 0.2 秒到约 63%，1 秒后基本到位；50 Hz 的发动机振动压到很小
static void test_filter(void)
{
    gforce_t s;
    gforce_reset(&s);
    float lat, lon;
    mount_t m = upright(0);
    feed(&s, &m, 0, 0, 3, &lat, &lon);
    feed(&s, &m, 0.5f, 0, 0.2f, &lat, &lon);
    CHECK_NEAR(lat, 0.5 * 0.615, 0.02);   // 离散：1 - (1 - 0.02/0.22)^10
    feed(&s, &m, 0.5f, 0, 0.8f, &lat, &lon);
    CHECK_NEAR(lat, 0.5, 0.01);

    // 横向 ±0.3 g、每帧翻转的振动（25 Hz）：输出摆幅小于 0.03 g
    gforce_reset(&s);
    feed(&s, &m, 0, 0, 3, &lat, &lon);
    float mx = 0;
    for (int i = 0; i < 100; i++) {
        feed(&s, &m, i % 2 ? 0.3f : -0.3f, 0, DT, &lat, &lon);
        if (i > 50 && fabsf(lat) > mx) mx = fabsf(lat);
    }
    CHECK(mx < 0.03f);
}

int main(void)
{
    RUN(test_calibration);
    RUN(test_convert);
    RUN(test_filter);
    return DONE();
}
