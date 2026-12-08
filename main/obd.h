#pragma once
// 汽车模式的 OBD 客户端：仪表当蓝牙中心，直连 ELM327 类 BLE 接头（Vgate iCar Pro 2S 等），不经过手机。
// 只在汽车模式下扫描和连接；连上过的接头地址存 NVS（命名空间 obd），以后只连它。
// 结果写进 ride_state：obd_state、obd_connected、rpm、coolant_c、batt_v、fuel_pct、gear 等和各自的 has_*，
// 车速交给 ble.c 的仲裁。设计见 docs/operation-logic.md 第 11 节、docs/obd-adapter.md 第 7 节。
// 打开 CONFIG_S3GATE_DEMO 时整个模块不启动，演示数据照旧。
#include <stdbool.h>
#include <stdint.h>

// ble_start 之后调一次
void obd_start(void);

// 给菜单用，任何任务都能调
bool obd_bound(void);    // 记住了一个接头
void obd_search(void);   // 立刻重新扫描（清零退避）；已连着时不动
void obd_forget(void);   // 忘掉记住的接头，断开，重新搜索

// 给 ble.c 用，只在 NimBLE 主机任务里调
struct ble_gap_disc_desc;
bool obd_ble_want_scan(void);
// 扫到一条广播：是要连的接头就停扫描、发起连接，返回 true
bool obd_ble_on_disc(const struct ble_gap_disc_desc *d, uint8_t own_addr);
// 记住了接头地址（和地址类型）、该找接头的时候：不扫描，直接按地址发起连接（会先停掉正在跑的扫描）。
// 发起了（或正在连）返回 true，调用方这次就别扫了
bool obd_ble_direct(uint8_t own_addr);
