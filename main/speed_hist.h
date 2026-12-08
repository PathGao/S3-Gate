#pragma once
// 最近 5 分钟车速历史（docs/operation-logic.md 第 6 节）：60 格 × 5 秒，每格存这 5 秒的最高、总和、样本数。
// 纯数据结构，不带锁，主机上可测（test/test_speed_hist.c）。
// 固件里只有一份，放在 ride_state.c 里和 ride_state 用同一把锁：蓝牙任务每秒在 ride_state_update 的锁里
// 写（ride_hist_locked），表盘用 ride_hist_get 整份复制出来再画。断电清空。
#include <stdbool.h>
#include <stdint.h>

enum { SPEED_HIST_N = 60, SPEED_HIST_MS = 5000 };

typedef struct {
    struct {
        int64_t slot;   // 这一格的时间编号（毫秒 / SPEED_HIST_MS），-1 = 空
        float max, sum;
        uint16_t n;     // 每秒采样的个数；n = 0 的格子只有最高值（收到过车速但还没到每秒那一拍）
    } b[SPEED_HIST_N];
} speed_hist_t;

void speed_hist_reset(speed_hist_t *h);
// 每秒一拍：记一个样本（总和、个数、最高）。没有有效车速时不调，那几格留空
void speed_hist_add(speed_hist_t *h, float kmh, int64_t now_ms);
// 每次收到新车速：只更新当前格的最高（每秒采样会漏掉两拍之间的瞬时最高）
void speed_hist_peak(speed_hist_t *h, float kmh, int64_t now_ms);
// 往前第 age 格（0 = 现在这一格）。有样本返回 true，avg 是这一格的平均；max 可为 NULL
bool speed_hist_at(const speed_hist_t *h, int64_t now_ms, int age, float *avg, float *max);
// 窗口内（最近 SPEED_HIST_N 格）的最高、平均（按样本加权）。没有样本返回 false
bool speed_hist_stats(const speed_hist_t *h, int64_t now_ms, float *max, float *avg);

// 固件里的那一份（ride_state.c）。get 在锁里整份复制；locked 只能在 ride_state_update 的回调里用
void ride_hist_get(speed_hist_t *out);
speed_hist_t *ride_hist_locked(void);
