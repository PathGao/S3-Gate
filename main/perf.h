#pragma once
// 性能测试模式（menuconfig S3GATE_PERF，默认关）：一个任务代替手指拖选择页、切表盘、进地图表盘，
// 串口每秒打一行 fps、绘制、推屏。disp.c 报时间，app.c 提供直接进某个表盘的入口。
#include "sdkconfig.h"
#if CONFIG_S3GATE_PERF
#include <stdbool.h>
#include <stdint.h>

void perf_start(void);
// 触摸读取时调：脚本在跑就返回 true 并给出假手指（pressed = 按着），真触摸不用
bool perf_touch(int *x, int *y, bool *pressed);
// LVGL 一帧：从开始刷新到交给推送任务，去掉等推送的时间算绘制；wait 是 LVGL 等推送腾出缓冲的时间
void perf_draw(int64_t draw_us, int64_t wait_us, int px, int64_t sync_us);   // px = 这帧重画了多少像素
// 推送任务推完一帧（只算 LVGL 新画的帧，转角度重送不算）
void perf_push(int64_t push_us);
int perf_disp_deg(void);   // disp.c：现在的画面角度

// app.c：按名字找表盘，返回 模式<<8 | 下标，找不到 -1；当前表盘同样编码。调用方持有 disp_lock
int app_perf_find(const char *name);
int app_perf_current(void);
void app_perf_open(int code);
#endif
