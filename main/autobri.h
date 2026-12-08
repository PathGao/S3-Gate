#pragma once
// 自动亮度（G2，docs/operation-logic.md 10.13）：白天用用户的手动亮度（设置键 br、快捷面板），夜间用夜间档（设置键 brn）。
// 日夜按 s3ext_night（设置键 nig + 手机 #n）；还不知道（没收到过 #n）时按钟点兜底：19:00–06:00 算夜间，钟没对过算白天。
// 手机连着又发过 #b（原版 App 的亮度功能）时听手机的。熄屏前的暗屏（disp_set_dim，X 的 S4）照旧在这之上再压到 20%。
// 纯函数部分主机上测：test/test_autobri.c
#include <stdbool.h>

#define AUTOBRI_NIGHT_FROM 19    // 钟点兜底：19 点起
#define AUTOBRI_NIGHT_TO 6       // 到 6 点

// night：s3ext_night 的结果（-1 不知道、0 白天、1 夜间）；clock_ok、hour：本地钟。返回 0 白天 1 夜间
static inline int autobri_night(int night, bool clock_ok, int hour)
{
    if (night >= 0) return night;
    if (!clock_ok) return 0;
    return hour >= AUTOBRI_NIGHT_FROM || hour < AUTOBRI_NIGHT_TO;
}

// 该用的亮度 %（5–100）。day 用户手动亮度；night_pct 夜间档，0 = 关掉自动亮度；phone_bri 手机 #b（5–255，0 = 没有）
static inline int autobri_pick(int day, int night_pct, int night, bool phone_on, int phone_bri)
{
    int v = day;
    if (phone_on && phone_bri > 0) v = (phone_bri * 100 + 127) / 255;
    else if (night_pct > 0 && night == 1 && night_pct < day) v = night_pct;   // 夜间档只往暗调，比白天还亮的不用
    return v < 5 ? 5 : v > 100 ? 100 : v;
}

#ifdef ESP_PLATFORM
#include "ride_state.h"
// app.c 每拍调一次：算出该用的亮度，和上次不同才 disp_set_brightness（变了打一行日志）
void autobri_tick(const ride_state_t *s);
// sys.c 改手动亮度时用：按最近一次 tick 的日夜、手机状态换算成现在该显示的亮度（开机还没 tick 时原样返回）
int autobri_shown(int day);
#endif
