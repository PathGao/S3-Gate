#pragma once
#include <stdbool.h>
#include "ride_state.h"

// 系统页面（panel.c），建在 lv_layer_top 上，盖住表盘、弹出层和手势层：
//   快捷面板：长按电源键打开（短按电源键在 app.c 里是回上一层）。时间、电量，左半圈拖动调亮度、右半圈拖动调音量，
//            熄屏、关机两个按钮（关机直接关，没有确认页），自动熄屏时长，换车型（回主页）、关于。
//   关于：型号、固件版本、蓝牙名、电池电压、开机时长。
// 都在 LVGL 线程里调用（持有 disp_lock）。
void panel_open(void);
void panel_close(void);
bool panel_is_open(void);         // 两个页面任何一个开着
// app 的 10 Hz 刷新里调用：更新时间和电量；8 秒没碰就自动收起，关机确认 6 秒没碰自动取消
void panel_tick(const ride_state_t *s);
