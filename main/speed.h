#pragma once
// 车速来源仲裁（docs/ARCHITECTURE.md「速度来源仲裁」）。纯 C，主机上测：test/test_speed.c。
#include <stdbool.h>
#include <stdint.h>
#include "ride_state.h"

// 各来源多久没更新算过期，毫秒。
// 传感器每秒通知一次。手机 App 车速不变就不重发 #v，所以手机的“更新时间”
// 取它最近一条任何消息（App 空闲时每 2 秒发心跳 P）。
#define SPEED_CSC_TIMEOUT_MS 3000
#define SPEED_OBD_TIMEOUT_MS 3000
#define SPEED_PHONE_TIMEOUT_MS 5000

typedef struct {
    bool valid;   // 来源连着且报过车速
    float kmh;
    int64_t ms;   // 最近一次更新
} speed_in_t;

// 下标用 speed_src_t：in[SPD_PHONE]、in[SPD_CSC]、in[SPD_OBD]，in[SPD_NONE] 不用。
// 优先级：CSC（轮速）> OBD > 手机 GPS，取第一个没过期的。都过期返回 SPD_NONE。
speed_src_t speed_pick(const speed_in_t in[4], int64_t now_ms);
