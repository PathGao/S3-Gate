#pragma once
// 三位一体标志：汽车在上、自行车左下、摩托右下，中间三条旋臂。moto_pixel 就绪页和主页（menu.c）共用。
#include "lvgl.h"

// 在 layer 上画标志。(x, y) 是旋臂中心；k 是缩放的千分比，1000 = 就绪页原大小（标志约 200×174）
void logo_paint(lv_layer_t *layer, int x, int y, int k);
// 某个模式（ride_mode_t）的图标视觉中心，相对旋臂中心，按 k 缩放
void logo_icon(int mode, int k, int *dx, int *dy);
// 点在 (dx, dy)（相对旋臂中心）算点哪个模式：按三条旋臂把平面分成三个 120° 扇形，最近的那个
int logo_hit(int dx, int dy);
