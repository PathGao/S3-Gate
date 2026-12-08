#pragma once
// 心率带（BLE Heart Rate 服务 0x180D，特征 Heart Rate Measurement 0x2A37）的解析和心率区间。
// 纯 C，不依赖 ESP-IDF，主机上测：test/test_hr.c。连接本身在 ble.c（按 #SB 绑定的 MAC 连）。
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// 这么久没有新测量就当没有心率（心率带一般每秒发一次）
#define HR_STALE_MS 5000

// 解析一条测量。flags 位 0：心率是 u16（否则 u8）。心率 0 当作没戴好，返回 false
bool hr_parse(const uint8_t *p, size_t n, int *bpm);

// 心率区间 1..5，按最大心率的 60/70/80/90 % 分（照 OpenRide sim_replay.c 的分法）。没填最大心率返回 0
uint8_t hr_zone(int bpm, int hr_max);
