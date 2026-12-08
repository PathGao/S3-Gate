#pragma once
// OTA 的状态机：只决定「下一步做什么」，不碰 flash 和网络。主机上测 test/test_dl_ota_sm.c。
//
//   空闲 ──start──▶ 接收 ──收齐且校验对──▶ 待切换 ──tick 时不忙、Mac 在线──▶ 切换（调用方设启动分区并重启）
//    ▲               │ 失败（热点、下载、校验、卡住）
//    │               ▼
//    │             退避 ──到点──▶ 接收（从头再下，BEGIN）
//    │               │ 已经试满 DL_OTA_TRIES 次
//    └───────────────┴──── cancel 在任何状态都回空闲
//
// 下载走 HTTP（dl_ota.c）：每读到一段就 chunk 一次，sid 不对（上一次会话的迟到数据）或偏移不对的块丢掉。
// 切换不用人确认，也不看车速（2026-12-08 用户定：骑行中重启、丢当前行程可以接受），
// 但要等「安静时刻」：调用方算 busy（导航快到路口、来电/配对弹出层开着、3 秒内碰过屏），不忙时 tick 才出 APPLY。
// 待切换一直等，不过期。
// 切换前还要确认 Mac 在线（2026-12-08 用户定）：新固件开机后要在 120 秒内等到 Mac 的 e2e_ack（dl_valid.h），
// Mac 睡着时切过去，好固件也会回滚。所以待切换时手机连着就每 DL_OTA_PING_MS 出一次 PING
// （调用方发 EVENT {"ev":"e2e","sid":N,"pre":1}），bridge 照常回 e2e_ack；最近 DL_OTA_MAC_MS 内收到过才切换。
// Mac 一直不在就一直等，醒来回了确认再切。
#include <stdbool.h>
#include <stdint.h>

typedef enum { DL_OTA_IDLE, DL_OTA_RECV, DL_OTA_WAIT, DL_OTA_READY } dl_ota_state_t;

typedef enum {
    DL_OTA_NONE,
    DL_OTA_BEGIN,    // （重新）开始：调用方开 WiFi、开 esp_ota、从头下载
    DL_OTA_WRITE,    // 把这块写进去；done = 最后一块，写完去校验
    DL_OTA_REQ,      // 块的偏移不对，丢掉（HTTP 顺序读，正常不会出现）
    DL_OTA_SHOW,     // 收齐且校验通过：进入待切换
    DL_OTA_RETRY,    // 这次失败了，退避后重试；reason 是原因，tries 是已失败次数
    DL_OTA_APPLY,    // 设启动分区并重启
    DL_OTA_ABORT,    // 放弃：关掉 esp_ota 句柄，reason 说明原因
    DL_OTA_REJECT,   // 这个事件在当前状态不允许，reason 说明原因，状态不变
    DL_OTA_PING,     // 待切换：发一条 EVENT {"ev":"e2e","sid":N,"pre":1}，问 Mac 在不在
} dl_ota_act_t;

typedef struct {
    dl_ota_state_t st;
    uint32_t sid, size, off;
    int64_t last_ms;    // 最近一次有进展（开始或收到对的块）
    int64_t retry_ms;   // 退避到这个时间再重试
    int tries;          // 已失败次数
    int64_t mac_ms;     // 待切换时最近一次收到 Mac 的 e2e_ack，-1 = 还没有
    int64_t ping_ms;    // 待切换时最近一次 PING
} dl_ota_t;

typedef struct {
    dl_ota_act_t act;
    uint32_t off;        // WRITE / REQ 之后的偏移
    bool done;           // WRITE：这是最后一块
    int tries;           // RETRY / ABORT：已失败次数
    const char *reason;  // RETRY / ABORT / REJECT
} dl_ota_out_t;

#define DL_OTA_TRIES 4              // 第一次 + 最多重试 3 次
#define DL_OTA_STALL_MS 30000       // 接收中 30 秒没进展算卡住（兜底：HTTP 自己也有超时）
#define DL_OTA_BACKOFF_MS 20000     // 第 n 次失败后等 n × 20 秒再试（20、40、60 秒）
#define DL_OTA_PING_MS 10000        // 待切换、手机连着时每 10 秒问一次 Mac
#define DL_OTA_MAC_MS 30000         // 30 秒内收到过 Mac 的 e2e_ack 才算在线

void dl_ota_init(dl_ota_t *o);
dl_ota_out_t dl_ota_start(dl_ota_t *o, uint32_t sid, uint32_t size, uint32_t max_size, int64_t now);
dl_ota_out_t dl_ota_chunk(dl_ota_t *o, uint32_t sid, uint32_t off, uint32_t len, int64_t now);
// 下载这一轮失败（热点没连上、HTTP 出错、长度不对）：退避重试或放弃
dl_ota_out_t dl_ota_fail(dl_ota_t *o, uint32_t sid, const char *reason, int64_t now);
// 收齐后的 sha256 / 镜像校验结果。不对也算一次失败（可能是传输出错），走重试
dl_ota_out_t dl_ota_verified(dl_ota_t *o, bool ok, int64_t now);
// 待切换时调用方随时可问：不忙且 Mac 在线就 APPLY（回空闲），否则 REJECT "busy" / "no_mac"（状态不变）
dl_ota_out_t dl_ota_apply(dl_ota_t *o, bool busy, int64_t now);
// 收到 e2e_ack：返回 NULL = 记下了（待切换、sid 对得上），否则是原因（"idle" 不在待切换，"sid" 对不上）
const char *dl_ota_mac_ack(dl_ota_t *o, uint32_t sid, int64_t now);
dl_ota_out_t dl_ota_cancel(dl_ota_t *o, const char *reason);
// 周期调用：接收卡住 → 失败；退避到点 → BEGIN；待切换且不忙、Mac 在线 → APPLY；
// 待切换、还不能切、手机连着、离上次 PING 满 DL_OTA_PING_MS → PING
dl_ota_out_t dl_ota_tick(dl_ota_t *o, int64_t now, bool busy, bool phone);
