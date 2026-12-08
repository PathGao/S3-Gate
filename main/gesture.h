#pragma once
// 点按和长按的判定（docs/operation-logic.md 4.1、4.3）。纯函数，主机上测 test/test_gesture.c。
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <math.h>

#define GEST_TAP_PX 36           // 点按：按下到松开移动小于 36 px
#define GEST_TAP_MIN_MS 30       // 且按了 30–600 ms：挡掉水珠、颠簸的极短接触，也挡掉按着不放
#define GEST_TAP_MAX_MS 600
#define GEST_STILL_PX 60         // 按住不动的容差（来电按住接听、长按共用）
#define GEST_LONG_MS 800         // 长按回上一层
#define GEST_RING_MS 300         // 按到 0.3 秒才出进度环，正常点按看不到

static inline bool gest_is_tap(int64_t held_ms, int dx, int dy)
{
    return abs(dx) < GEST_TAP_PX && abs(dy) < GEST_TAP_PX && held_ms >= GEST_TAP_MIN_MS && held_ms <= GEST_TAP_MAX_MS;
}

static inline bool gest_still(int dx, int dy) { return abs(dx) < GEST_STILL_PX && abs(dy) < GEST_STILL_PX; }

// 长按进度：-1 = 还不显示环；0..999 = 环的进度（千分）；1000 = 到了，触发
static inline int gest_long(int64_t held_ms)
{
    if (held_ms < GEST_RING_MS) return -1;
    if (held_ms >= GEST_LONG_MS) return 1000;
    return (int)((held_ms - GEST_RING_MS) * 1000 / (GEST_LONG_MS - GEST_RING_MS));
}

// ---- 跟手换表盘（G15，docs/operation-logic.md 10.13）----
// 横向拖过 24 px、且横向是竖向的两倍以上，新表盘开始跟手（比 LVGL 认滑动的 50 px 早，旧的「滑完才换」不会再触发）
#define GEST_SWIPE_START_PX 24
static inline bool gest_swipe_start(int dx, int dy) { return abs(dx) >= GEST_SWIPE_START_PX && abs(dx) > 2 * abs(dy); }

// 松手：拖了 dist px（朝换表盘的方向为正），松手前约 80 ms 的手速 v px/ms（同样朝换表盘的方向为正），屏宽 w。
// 甩得够快（≥ 0.3 px/ms）就换；慢慢拖过三分之一屏、松手时没往回拉（> −0.3）也换；否则弹回
static inline bool gest_swipe_commit(int dist, float v, int w)
{
    return v >= 0.3f || (dist * 3 > w && v > -0.3f);
}

// 松手后滑完剩下的 rest px 用多久：按手指的速度走（太慢按 0.8 px/ms），60–300 ms
static inline int gest_swipe_ms(int rest, float v)
{
    float s = fabsf(v) < 0.8f ? 0.8f : fabsf(v);
    int ms = (int)(abs(rest) / s);
    return ms < 60 ? 60 : ms > 300 ? 300 : ms;
}
