#pragma once
#include <stdbool.h>
// 蓝牙：外设给 MotoNav App 连（导航、手机车速），中心去连速度/踏频、心率、功率传感器（按 #SB 绑定的 MAC）。
// 结果都写进 ride_state。在 ride_state_init 和 nvs_flash_init 之后调用一次。
void ble_start(void);
// 给手机发一条 TX 通知（MotoNav 协议第 3 节）。没连上或没订阅时什么也不做。任何任务都能调。
// 发出去返回 true（没连、没订阅、通知缓冲满返回 false）
bool ble_phone_send(const char *msg);
// devlink 用（docs/devlink.md 第 1 节），任何任务都能调：
// 发二进制通知（长度按 n，不看 0 结尾），返回值同 ble_phone_send
#include <stddef.h>
#include <stdint.h>
bool ble_phone_bin(const uint8_t *p, size_t n);
// 手机连着且订阅了 TX 时返回 ATT MTU，否则 0（0 = 现在发不了）
int ble_phone_mtu(void);
// 手机连接的 RSSI，没连或读不到返回 false
bool ble_phone_rssi(int *rssi);
// 最近一次收到 'M' 大块数据的时间（esp_timer 毫秒），0 = 没收到过
int64_t ble_phone_bulk_ms(void);
#include <stdint.h>
// 手机改了 k 类（S3_SB_CSC/HR/PWR）的绑定，mac = NULL 是解绑。回报 G,B。只在 NimBLE 主机任务里调
void ble_sensor_bind(int k, const uint8_t *mac);
// #SB?：三类传感器各报一次 G,B。只在 NimBLE 主机任务里调
void ble_sensor_report_all(void);
// obd.c 在 ride_state_update 的锁里调：OBD 车速（ride_state.obd_kmh*）交给车速仲裁，重算 speed_kmh / speed_src
#include "ride_state.h"
void ble_speed_locked(ride_state_t *s, int64_t now);
// 中心连接（OBD 接头、传感器）用的连接参数：45 ms、latency 0、supervision 4 s，发起连接时扫描占空比 50%
struct ble_gap_conn_params;
const struct ble_gap_conn_params *ble_central_params(void);
// 打一行连接参数（间隔、latency、supervision、PHY、MTU、数据长度）。dle_tx/dle_rx 是最近一次数据长度变化事件的值，
// 没收到过给 -1。只在 NimBLE 主机任务里调；调用方自己限频（连接事件本来就少）
void ble_log_link(const char *who, uint16_t conn, int dle_tx, int dle_rx);
