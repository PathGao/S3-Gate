#pragma once
#include <stdbool.h>

// 根据重力方向算画面要转多少度。纯计算，不碰硬件和界面。
// 规则：板子停稳才更新目标角度（骑车晃动、颠簸时锁住），离 90° 整数倍很近就吸过去，
// 显示角度向目标缓动。
typedef struct {
    float fx, fy;     // 平滑后的重力方向（单位向量）
    float ref_deg;    // 判断是否停稳的参考方向
    float still_s;    // 已连续停稳多久
    bool has_target;  // 还没停稳过一次时为 false
    int target_deg;   // 目标：画面顺时针旋转度数，-179..180
    float out_deg;    // 当前显示的角度（缓动中）
    int shown_deg;    // 上次交出去的整数角度
} level_t;

void level_reset(level_t *s);

// 喂一帧屏幕坐标系下的重力（x 向右、y 向下，单位 g），dt 秒。
// 显示角度变了时返回 true，并写入 *out_deg。
bool level_step(level_t *s, float gx, float gy, float gz, float dt, int *out_deg);
