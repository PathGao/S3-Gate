#pragma once
// OBD 适配器的蓝牙连接状态机：什么时候扫描、连上没有、断了等多久再试。纯 C，主机上测：test/test_obd.c。
// 会话（初始化、轮询）在 obd_sess.h，蓝牙收发在 obd.c。
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    OC_OFF,          // 不在汽车模式
    OC_SCAN,         // 扫描中
    OC_CONNECTING,   // 发起了连接，或连上了在发现服务、打开通知
    OC_UP,           // 通了，会话在跑
    OC_WAIT,         // 退避，到 until 再扫
} oc_state_t;

typedef struct {
    oc_state_t st;
    int64_t since;        // 进入当前状态的时间
    int64_t until;        // OC_WAIT 到期
    uint8_t fails;        // 连续失败（没找到、连不上、断开）次数，决定退避
    bool not_found;       // 最近一次扫描窗口里没找到（界面显示「找不到接头」）
    bool idle_drop;       // 是熄火后主动断开的（等得久，界面仍显示「车辆无回应」）
} obd_conn_t;

#define OC_SCAN_WINDOW_MS 20000      // 一次扫这么久没找到算「找不到」
#define OC_BACKOFF_MIN_MS 2000       // 失败后的等待：2、4、8……秒
#define OC_BACKOFF_MAX_MS 60000      // ……最多 1 分钟
#define OC_IDLE_WAIT_MS (10 * 60 * 1000)   // 熄火断开后至少等 10 分钟（docs/obd-adapter.md 7.5）

void oc_init(obd_conn_t *c);
void oc_mode(obd_conn_t *c, bool car, int64_t now);   // 每拍调：是不是汽车模式
void oc_found(obd_conn_t *c, int64_t now);            // 扫到了、发起了连接
void oc_ready(obd_conn_t *c, int64_t now);            // 服务、特征、通知都好了
void oc_fail(obd_conn_t *c, int64_t now);             // 连不上、发现服务失败、断开
void oc_live(obd_conn_t *c);                          // 车有回答：清零失败计数
void oc_idle_drop(obd_conn_t *c, int64_t now);        // 熄火够久，主动断开
void oc_search(obd_conn_t *c, int64_t now);           // 用户点「搜索」：立刻重扫，清零退避
void oc_tick(obd_conn_t *c, int64_t now);             // 扫描窗口到期、退避到期
static inline bool oc_want_scan(const obd_conn_t *c) { return c->st == OC_SCAN; }
// 退避时长（第 fails 次失败后）
int64_t oc_backoff_ms(uint8_t fails);
