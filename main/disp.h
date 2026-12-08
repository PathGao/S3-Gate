#pragma once
#include <stdbool.h>
#include "esp_err.h"

// 屏幕、触摸和 LVGL 的接线。LVGL 在两块整帧缓冲上轮流画（不旋转），
// 推送任务在另一个核上等屏幕的 TE 信号、只把改过的行边旋转边送屏；画和推同时进行。
// 旋转角度变了也只重送、不重画。细节见 docs/ARCHITECTURE.md「显示」。
esp_err_t disp_init(void);

// 改 LVGL 对象前后调用。可重入。
bool disp_lock(int timeout_ms);  // -1 一直等
void disp_unlock(void);

// 画面顺时针旋转角度。任何任务都能调用。
void disp_set_rotation(int deg);

// 亮度 0..100 和开关屏。亮度命令和画面走同一条总线，所以只记下来，由推送任务在两帧之间发出。
// 关屏时 LVGL 不画也不送；开屏时整屏重画，画好才开显示。关屏 5 分钟后面板进睡眠（SLPIN），再开要多等约 120 ms。
// 任何任务都能调用。
void disp_set_brightness(int pct);
void disp_set_power(bool on);
bool disp_is_on(void);

// 熄屏前的暗屏阶段：亮度先降到 20%（设定比这低就不动），有动作再恢复。亮屏（disp_set_power(true)）时自动取消。
void disp_set_dim(bool dim);
