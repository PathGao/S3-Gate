#pragma once
#include <stdbool.h>

// 从加速度计算车的横向、纵向 G 值。纯计算，不碰硬件和界面。
// 输入和 level_step 一样是屏幕坐标系下的重力读数（x 向右、y 向下、z 垂直屏幕往里，单位 g）。
// 去重力：板子停稳时把读数当重力基准（开机第一次停稳 2 秒直接取，之后停稳时慢慢跟踪，
// 装车角度大改时停稳 2 秒重取）。动起来时 读数 - 基准 就是车的加速度，再投影到水平面。
// 水平面里的方向：横向 = 屏幕上的水平线（向右为正），纵向 = 和它垂直的水平方向，
// 竖装/斜装时是垂直屏幕往里（屏幕背面朝车头），平放时是屏幕上方。装反了改 gforce.c 的 G_YAW_DEG。
typedef struct {
    float lp[3];      // 平滑后的读数
    float ref[3];     // 判断是否停稳的参考
    float still_s;    // 已连续停稳多久
    float g0[3];      // 重力基准
    bool has_g0;      // 还没停稳过一次时为 false
    bool primed;      // lp 已用第一帧初始化
} gforce_t;

void gforce_reset(gforce_t *s);

// 喂一帧，dt 秒。有重力基准后返回 true，并写入横向（右为正）、纵向（加速为正）G 值。
bool gforce_step(gforce_t *s, float gx, float gy, float gz, float dt, float *lat, float *lon);
