#pragma once
// OTA 后第一次开机的自检判定：什么时候确认新固件、什么时候主动回滚。只做判定，不碰 esp_ota、BLE、WiFi。
// 主机上测 test/test_dl_valid.c。devlink 任务每秒调一次 step，按返回的动作做事，再把结果报回来。
//
//   待验证 ──界面稳定 30 秒，且下面要求的都满足──▶ MARK ──成功──▶ 结束
//     │       （1）重启前手机连着的：手机连回来过                   └─失败─▶ 下一秒再 MARK，连续失败 3 次 → 回滚
//     │       （2）要求端到端（dl_valid_require）：收到 Mac 回的 e2e_ack，sid 对得上
//     │       （3）这次开机是 WiFi OTA 之后（有 sid）：收到 e2e_ack 以后试连热点，拿到 IP
//     ├── 需要手机、90 秒内没连回来 ──▶ ROLLBACK（no_phone_90s）
//     ├── 要求端到端、开机 120 秒还没收到对的 e2e_ack ──▶ ROLLBACK（no_e2e_ack）
//     ├── 要求 WiFi、试了 DL_VALID_WIFI_TRIES 次都没拿到 IP ──▶ ROLLBACK（no_wifi）
//     └── 开机 180 秒还没通过 ──▶ ROLLBACK（WiFi 还没好是 no_wifi，否则 selftest_timeout）
//   ROLLBACK 的 API 正常不返回；失败返回时调用方报 rollback_failed，下一秒再 ROLLBACK，
//   连续失败 3 次改要 RESTART：待验证的镜像不确认就重启，bootloader 会把它标成 aborted、启动旧版本。
//
// 端到端：手机连着时每 DL_VALID_E2E_REQ_MS 发一次 E2E_REQ（调用方发 EVENT {"ev":"e2e","sid":N}），
// Mac 的 bridge 收到后回下行命令 {"op":"e2e_ack","sid":N}。收到它说明「圆屏 → App → MQTT → Mac → MQTT → App → 圆屏」
// 整条回路是通的（上行帧、bridge、下行命令解析都没坏）。sid 是这次 OTA 的会话号，没有就是 0。
// e2e_ack 不签名：它只能让一个已经验过签的固件转正，伪造的最坏结果是「本该回滚的没回滚」（docs/devlink.md 第 4 节）。
#include <stdbool.h>
#include <stdint.h>

#define DL_VALID_STABLE_MS 30000    // 界面起来后稳定跑满 30 秒
#define DL_VALID_PHONE_MS 90000     // 重启前手机连着的，开机 90 秒内要重新连上
#define DL_VALID_E2E_MS 120000      // 要求端到端时，开机 120 秒内要收到 e2e_ack
#define DL_VALID_E2E_REQ_MS 10000   // 手机连着、还没收到 e2e_ack 时，每 10 秒再发一次请求（请求或确认可能丢）
#define DL_VALID_WIFI_TRIES 2       // 连热点试几次（每次调用方最多等 20 秒拿 IP）
#define DL_VALID_TOTAL_MS 180000    // 开机 180 秒内必须通过，否则回滚
#define DL_VALID_MARK_TRIES 3
#define DL_VALID_RB_TRIES 3

typedef enum {
    DL_VALID_NONE,
    DL_VALID_MARK,       // 调 esp_ota_mark_app_valid_cancel_rollback，结果报 dl_valid_marked
    DL_VALID_ROLLBACK,   // 调 esp_ota_mark_app_invalid_rollback_and_reboot，原因在 why；返回了就报 dl_valid_rollback_failed
    DL_VALID_RESTART,    // 回滚 API 一直失败：直接 esp_restart
    DL_VALID_E2E_REQ,    // 发一条 EVENT {"ev":"e2e","sid":<v->sid>}，等 Mac 回 e2e_ack
    DL_VALID_WIFI,       // 开 WiFi 连热点、等 IP，然后关掉；结果报 dl_valid_wifi_done
} dl_valid_act_t;

typedef struct {
    bool pending;        // 还在待验证
    bool need_phone;
    bool phone_seen;
    bool need_e2e;       // 要收到 Mac 回的 e2e_ack（dl_valid_require）
    bool need_wifi;      // 要连上热点拿到 IP（WiFi OTA 之后的开机）
    bool acked, wifi_ok, wifi_busy;
    bool rolling;        // 已经决定回滚，不再回头确认
    uint32_t sid;        // e2e_ack 要带的会话号
    int64_t ui_up;       // 界面这次连续活着的起点，0 = 现在没活着
    int64_t req_ms;      // 上次发 E2E_REQ 的时刻，-1 = 还没发过
    int64_t phone_ms, ack_ms, wifi_ms;   // 手机连回来、收到 e2e_ack、拿到 IP 的开机毫秒，-1 = 还没有（valid 事件报出来）
    int wifi_tries;
    int mark_fails, rb_fails;
    const char *why;     // 回滚原因（写进 NVS rbw，回滚后旧固件的 boot 事件报出来）
} dl_valid_t;

void dl_valid_init(dl_valid_t *v, bool pending, bool need_phone);
// 加上端到端要求：转正前要收到 sid 对得上的 e2e_ack；need_wifi 时收到以后还要连上热点拿到 IP。
// 待验证的开机调用方都要调（devlink.c），sid = 这次 OTA 的会话号（没有就 0），need_wifi = 有会话号（WiFi OTA 之后）
void dl_valid_require(dl_valid_t *v, uint32_t sid, bool need_wifi);
// now = 开机毫秒；phone_up = 手机现在连着；ui_alive = 界面活着（app_init 跑完且 LVGL 定时器 2 秒内转过）
dl_valid_act_t dl_valid_step(dl_valid_t *v, int64_t now, bool phone_up, bool ui_alive);
// 收到 e2e_ack：返回 NULL = 收下了（sid 对得上、还在等），否则是 reject 的原因（"idle" 不在等，"sid" 对不上）
const char *dl_valid_e2e_ack(dl_valid_t *v, uint32_t sid, int64_t now);
void dl_valid_wifi_done(dl_valid_t *v, bool ok, int64_t now);
void dl_valid_marked(dl_valid_t *v, bool ok);
void dl_valid_rollback_failed(dl_valid_t *v);
