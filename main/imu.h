#pragma once
#include "esp_err.h"

#include <stdint.h>

// QMI8658 六轴（加速度计 + 陀螺仪）和片上温度，挂在板级包的 I2C 总线上（地址 0x6B）。
typedef struct {
    float acc[3];        // 单位 g，芯片坐标系
    float gyr[3];        // 度/秒，芯片坐标系
    uint8_t temp[2];     // 温度寄存器原值（低、高字节），换算见 onboard_chip_c
} imu_sample_t;

esp_err_t imu_init(void);
// 一次读完温度、加速度、角速度（0x33 起连续 14 字节）
esp_err_t imu_read(imu_sample_t *out);
