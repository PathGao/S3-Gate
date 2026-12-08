#pragma once
#include <stdbool.h>

// 一台设备同一时刻只处于一种模式。模式决定蓝牙连谁、首页画什么。
typedef enum {
    RIDE_MODE_MOTO = 0, // 摩托：手机 MotoNav App 推导航
    RIDE_MODE_BIKE,     // 自行车：码表
    RIDE_MODE_CAR,      // 汽车：蓝牙 OBD
    RIDE_MODE_COUNT,
} ride_mode_t;

ride_mode_t mode_load(void);          // NVS 里没有或值越界时返回摩托
bool mode_saved(void);                // NVS 里存过模式（false = 第一次开机，开机停在主页等用户选）
void mode_save(ride_mode_t mode);
ride_mode_t mode_next(ride_mode_t mode);
const char *mode_name(ride_mode_t mode);
// 每个模式上次用的表盘序号。没存过返回 0，越界由调用方处理。
int mode_dial_load(ride_mode_t mode);
void mode_dial_save(ride_mode_t mode, int dial);
// 表盘配色下标（NVS 键 palMMDD，MM 模式、DD 表盘序号，docs/phone-app-design.md 6.3 #SP）。没存过返回 -1。
int mode_pal_load(ride_mode_t mode, int dial);
void mode_pal_save(ride_mode_t mode, int dial, int pal);
