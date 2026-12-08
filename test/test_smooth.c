// 主机上跑：cc -I main test/test_smooth.c main/smooth.c -lm -o /tmp/test_smooth && /tmp/test_smooth
#include "check.h"
#include "smooth.h"

static smooth_t s;
static int pct, min;

static void tick(int n, bool speed_ok, float kmh, bool has_g, float lat, float lon)
{
    for (int i = 0; i < n; i++) smooth_tick(&s, speed_ok, kmh, has_g, lat, lon, &pct, &min);
}

// 开机停着：有 G 值也不计，两项 -1；没有车速来源时同样不计
static void parked(void)
{
    smooth_reset(&s);
    tick(120, true, 0, true, 0.4f, 0);
    CHECK_EQ(pct, -1);
    CHECK_EQ(min, -1);
    tick(10, true, SMOOTH_MOVING_KMH, true, 0, 0);   // 正好 3 km/h 不算行驶
    CHECK_EQ(pct, -1);
    tick(10, false, 50, true, 0, 0);                 // 没有有效车速
    CHECK_EQ(pct, -1);
    CHECK_EQ(min, -1);
}

// 没有 G 值：行驶中也是 -1；G 值掉了以后两项回到 -1，恢复后接着原来的累计
static void no_g(void)
{
    smooth_reset(&s);
    tick(30, true, 40, false, 0, 0);
    CHECK_EQ(pct, -1);
    CHECK_EQ(min, -1);
    tick(10, true, 40, true, 0.05f, 0);
    CHECK_EQ(pct, 100);
    tick(5, true, 40, false, 0, 0);
    CHECK_EQ(pct, -1);
    CHECK_EQ(min, -1);
    tick(10, true, 40, true, 0.3f, 0);
    CHECK_EQ(pct, 50);   // 10 柔和 / 20 判过；没 G 的 5 秒不判
}

// 占比：合成 G = √(横² + 纵²)，0.1 和 -0.1 合成 0.14 算柔和，0.12 和 0.12 合成 0.17 不算；四舍五入；停车的秒不进分母
static void ratio(void)
{
    smooth_reset(&s);
    tick(73, true, 60, true, 0.1f, -0.1f);    // 0.141 g 柔和
    tick(27, true, 60, true, 0.12f, 0.12f);   // 0.17 g 不柔和
    CHECK_EQ(pct, 73);
    tick(200, true, 0, true, 0.5f, 0);        // 等灯：不进占比
    CHECK_EQ(pct, 73);
    smooth_reset(&s);
    tick(2, true, 60, true, 0, 0);
    tick(1, true, 60, true, 0, 0.3f);
    CHECK_EQ(pct, 67);   // 2/3 = 66.7 → 67
}

// 分钟：从第一次行驶那一拍起算，停车也接着走，向下取整
static void minutes(void)
{
    smooth_reset(&s);
    tick(500, true, 0, true, 0, 0);
    tick(1, true, 20, true, 0, 0);
    CHECK_EQ(min, 0);
    tick(59, true, 0, true, 0, 0);
    CHECK_EQ(min, 0);
    tick(1, true, 0, true, 0, 0);
    CHECK_EQ(min, 1);
    tick(19 * 60, true, 50, true, 0, 0);
    CHECK_EQ(min, 20);
    CHECK_EQ(pct, 100);
}

int main(void)
{
    RUN(parked);
    RUN(no_g);
    RUN(ratio);
    RUN(minutes);
    return DONE();
}
