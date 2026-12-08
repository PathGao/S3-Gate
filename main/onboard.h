#pragma once
#include <stdint.h>

// 板上传感器和本机读数的换算。纯计算，不碰硬件，主机上能测（test/test_onboard.c）。

// QMI8658 温度寄存器（0x33 低字节、0x34 高字节，有符号，1/256 ℃ 一格）→ ℃
float onboard_chip_c(uint8_t lo, uint8_t hi);

// 车内温度估算：片上温度减偏移（设置键 ctof，0.1 ℃ 一格），四舍五入到整度。
// 这是估算：量的是芯片自己，板子自热（ESP32-S3、屏幕背光）让它比车里空气高，偏移就是扣掉这一截。
// 误差见 docs/data-sources.md 3.4。
int onboard_cabin_c(float chip_c, int off_x10);

// CPU 占用 %：两次采样之间，各核空闲任务运行时间之和 ÷（经过的时间 × 核数），再用 100 减。
// 时间单位相同即可（固件里都是微秒）。wall 为 0 时返回 -1。结果夹到 0..100
int onboard_cpu_pct(uint32_t idle_sum, uint32_t wall, int cores);
