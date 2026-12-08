#pragma once
// devlink 组件内部各文件共用的东西（不对外）
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include "dl_cmd.h"

#define DL_NVS_NS "devlink"   // 命名空间（docs/devlink.md 第 2 节 wifi 命令）

int64_t dl_now_ms(void);
// 发一条 EVENT（JSON，printf 格式）。任何任务都能调；没连手机时存着，连上补发
void dl_event(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
// OTA 事件 {"ev":"ota","st":…,"sid":N…}，每条都带会话号（Mac 按它对上是哪一轮）。f 版的 extfmt 拼 ,"k":v 片段
void dl_ota_event(uint32_t sid, const char *st);
void dl_ota_eventf(uint32_t sid, const char *st, const char *extfmt, ...) __attribute__((format(printf, 3, 4)));
// 把事件环里排着的事件同步发出去，直到发完或过了 max_ms（没连手机就立刻返回）。只能在 devlink 任务里调，重启前用
void dl_flush_events(int max_ms);
// devlink 发起的重启：在 NVS 留快进标记（下次开机跳过主页倒数）和「重启前手机连着没」，
// ota_label 非 NULL 时记下要切去的分区和会话号 sid（新固件自检、旧固件认出回滚、boot 事件带 sid 用）。不重启，调用方接着重启
void dl_before_restart(const char *ota_label, uint32_t sid);

// ---- dl_ota.c：WiFi 下载、校验、切换 ----
void dl_otax_init(void);
// ota 命令：返回 NULL = 开始了，否则拒绝原因
const char *dl_otax_start(const dl_cmd_t *c);
// ota_cancel：返回 true = 有在进行的被取消了
bool dl_otax_cancel(void);
// devlink 任务每秒调：重试、启动下载任务；待切换、busy == NULL 且 Mac 30 秒内回过 e2e_ack 时切换并重启（不返回）；
// 待切换、手机连着时每 10 秒发 EVENT {"ev":"e2e","sid":N,"pre":1} 问 Mac 在不在。只在 devlink 任务里调
void dl_otax_tick(int64_t now, const char *busy, bool phone);
// 收到 e2e_ack 时问待切换的 OTA 收不收：返回 NULL = 收下（记作 Mac 在线），否则原因（"idle"、"sid"）
const char *dl_otax_mac_ack(uint32_t sid, int64_t now);
// 新固件自检的 WiFi 检查（dl_valid.h 的 DL_VALID_WIFI）：后台任务连 NVS 里的热点、等到 IP（最多 20 秒），
// 然后照 OTA 下载的做法立刻断开、deinit（平时不开 WiFi，省电，也不和 BLE 分射频）。
// 返回 false = 没开始（下载任务正占着 WiFi，或任务建不起来），调用方当这次没连上
bool dl_otax_wifi_check(void);
// 检查结果：-1 = 没有新结果（还在跑或没开始），0 = 没拿到 IP，1 = 拿到了。读到 0/1 一次以后复位
int dl_otax_wifi_result(void);

// ---- dl_ui.c：lv_layer_top 上的提示、触摸时间、界面起来的时刻 ----
void dl_ui_init(void);
int64_t dl_ui_alive_ms(void);     // LVGL 最近一次跑到我们的定时器的时刻，0 = 还没跑过
int64_t dl_ui_touch_ms(void);     // 最近一次碰屏，0 = 开机后没碰过
void dl_ui_rec(int secs);         // 录音中显示「● 录音 N 秒」，-1 收起
void dl_ui_mark(uint32_t id);     // 显示「已标记 #N」2 秒
void dl_ui_updating(void);        // 「更新中」，重启前闪一下
