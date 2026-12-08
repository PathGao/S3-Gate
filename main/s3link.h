#pragma once
// S3 扩展在固件里的接线（docs/phone-app-design.md 第 6 节）：本连接是不是扩展 App（收过 #SH）、
// 订阅掩码、设置键的 NVS 读写、骑行模型每秒一步、G, / D, 回传。解析本身在 s3ext.c。
// 除 s3link_send / s3link_report_* 外都只在 NimBLE 主机任务里调。
#include <stdbool.h>
#include <stdint.h>
#include "ride_state.h"
#include "s3ext.h"

void s3link_init(void);                 // ble_start 里调一次：从 NVS 读设置和踏频习惯
void s3link_connect(bool up);           // 手机连上 / 断开：扩展标记和订阅清零
void s3link_subscribed(void);           // 手机订阅了通知：下一秒发一次 V,
// 一条扩展命令已经由 ble.c 在锁里 s3ext_apply 过，这里处理回包、设置、订阅
void s3link_after(const s3_msg_t *m);
// 每秒，在 ride_state_update 的锁里调：骑行模型一步，准备好要发的 G,LR / G,LM / D,
void s3link_tick_locked(ride_state_t *s, int64_t now_ms);
// 每秒，锁外调：把 s3link_tick_locked 准备好的消息发出去
void s3link_flush(void);
// G,LG 订阅着时为真（ble.c 据此开 10 Hz 定时）
bool s3link_want_lg(void);
void s3link_send_lg(const ride_state_t *s, int64_t now_ms);
int s3link_wheel_mm(void);              // 设置键 whl（轮周长 mm）
int32_t s3link_cfg(int key);            // 数值设置键的当前值（s3_key_t，S3K_NUM_COUNT 以内），任何任务都能读
// 传感器绑定（#SB，存 NVS）：k 类绑定了就把 MAC 拷进 mac 返回 true。s3link_init 之后能调
bool s3link_bound(int k, uint8_t mac[6]);
// G,B,类,MAC,状态（ble.c 在绑定或连接状态变化时调）
void s3link_report_bind(int k, const uint8_t *mac, int state);

// 只在本连接收过 #SH 时发，任何任务都能调
void s3link_send(const char *msg);
// 界面换了模式 / 表盘（仪表上手动切或应用了 #SM #SD），回报 G,M / G,D
void s3link_report_mode(int mode);
void s3link_report_dial(int mode, int dial);
// 配色变了（屏上点按或应用了 #SP），回报 G,P
void s3link_report_pal(int mode, int dial, int pal);
// 地图表盘的样式变了（换表盘、换配色、离开地图表盘），回报 G,MS（uk_map.c 调，s3ext_fmt_mapstyle 格式化好的整条）；
// 记下最后一条，手机重连握手（#SH）后补发
void s3link_report_mapstyle(const char *line);
