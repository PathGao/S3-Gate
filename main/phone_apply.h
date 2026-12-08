#pragma once
// 把一条已解析的 MotoNav 原命令写进状态。纯 C，不依赖 ESP-IDF：
// ble.c 在 ride_state_update 的锁里调，tools/preview 的 --replay 也用它，两边画出来的是同一份状态。
// 车速（#v，和 #p 最后一个字段）不在这里写：ble.c 按来源仲裁（speed.c），preview 自己照抄一份简化的。
#include "ride_state.h"
#include "motonav.h"

void phone_apply(ride_state_t *s, const mn_msg_t *m, int64_t now_ms);
// 退出导航（C）或断开时清掉导航附加元素
void phone_nav_reset(ride_state_t *s);
