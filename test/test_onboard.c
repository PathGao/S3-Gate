// 主机上跑：cc -I main test/test_onboard.c main/onboard.c -lm -o /tmp/test_onboard && /tmp/test_onboard
#include "check.h"
#include "onboard.h"

// 温度寄存器：有符号 16 位，1/256 ℃ 一格（QMI8658 数据手册 TEMP_L/TEMP_H）
static void chip_temp(void)
{
    CHECK_NEAR(onboard_chip_c(0x00, 0x00), 0, 1e-6);
    CHECK_NEAR(onboard_chip_c(0x80, 0x1E), 30.5, 1e-6);    // 0x1E80 = 7808 → 30.5 ℃
    CHECK_NEAR(onboard_chip_c(0x00, 0xFB), -5.0, 1e-6);    // 0xFB00 = -1280 → -5 ℃
    CHECK_NEAR(onboard_chip_c(0x40, 0x00), 0.25, 1e-6);
}

// 车内温度 = 片上温度 − 偏移（0.1 ℃ 一格），四舍五入
static void cabin(void)
{
    CHECK_EQ(onboard_cabin_c(30.5f, 60), 25);    // 30.5 − 6.0 = 24.5 → 25（远离零的方向）
    CHECK_EQ(onboard_cabin_c(30.4f, 60), 24);
    CHECK_EQ(onboard_cabin_c(28.0f, 0), 28);
    CHECK_EQ(onboard_cabin_c(-2.0f, 60), -8);
    CHECK_EQ(onboard_cabin_c(41.26f, 125), 29);  // 41.26 − 12.5 = 28.76
}

// CPU 占用：2 秒、两核，空闲合计 3 秒 → 忙 25%
static void cpu(void)
{
    CHECK_EQ(onboard_cpu_pct(3000000, 2000000, 2), 25);
    CHECK_EQ(onboard_cpu_pct(4000000, 2000000, 2), 0);     // 全空闲
    CHECK_EQ(onboard_cpu_pct(4100000, 2000000, 2), 0);     // 采样抖动让空闲略超总时间：夹到 0
    CHECK_EQ(onboard_cpu_pct(0, 2000000, 2), 100);
    CHECK_EQ(onboard_cpu_pct(1990000, 2000000, 1), 1);     // 0.5% 四舍五入到 1
    CHECK_EQ(onboard_cpu_pct(100, 0, 2), -1);
    // 计数器是 32 位微秒，71 分钟回绕一次：调用方用无符号减法求差，差值本身不会回绕
    uint32_t a0 = 0xFFFFF000u, a1 = a0 + 1500000u, t0 = 0xFFFFFF00u, t1 = t0 + 2000000u;
    CHECK_EQ(onboard_cpu_pct(a1 - a0, t1 - t0, 1), 25);
}

int main(void)
{
    RUN(chip_temp);
    RUN(cabin);
    RUN(cpu);
    return DONE();
}
