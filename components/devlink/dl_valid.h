#pragma once
// OTA 后第一次开机的自检判定：什么时候确认新固件、什么时候主动回滚。只做判定，不碰 esp_ota。
// 主机上测 test/test_dl_valid.c。devlink 任务每秒调一次 step，按返回的动作调 esp_ota_*，再把结果报回来。
//
//   待验证 ──界面稳定 30 秒且（不需要手机或手机连回来过）──▶ MARK ──成功──▶ 结束
//     │                                                      └─失败─▶ 下一秒再 MARK，连续失败 3 次 → 回滚
//     ├── 需要手机、90 秒内没连回来 ──▶ ROLLBACK（no_phone_90s）
//     └── 开机 120 秒还没通过（界面一直不稳、或者 MARK 卡住）──▶ ROLLBACK（selftest_timeout）
//   ROLLBACK 的 API 正常不返回；失败返回时调用方报 rollback_failed，下一秒再 ROLLBACK，
//   连续失败 3 次改要 RESTART：待验证的镜像不确认就重启，bootloader 会把它标成 aborted、启动旧版本。
#include <stdbool.h>
#include <stdint.h>

#define DL_VALID_STABLE_MS 30000    // 界面起来后稳定跑满 30 秒
#define DL_VALID_PHONE_MS 90000     // 重启前手机连着的，开机 90 秒内要重新连上
#define DL_VALID_TOTAL_MS 120000    // 开机 120 秒内必须通过，否则回滚
#define DL_VALID_MARK_TRIES 3
#define DL_VALID_RB_TRIES 3

typedef enum {
    DL_VALID_NONE,
    DL_VALID_MARK,       // 调 esp_ota_mark_app_valid_cancel_rollback，结果报 dl_valid_marked
    DL_VALID_ROLLBACK,   // 调 esp_ota_mark_app_invalid_rollback_and_reboot，原因在 why；返回了就报 dl_valid_rollback_failed
    DL_VALID_RESTART,    // 回滚 API 一直失败：直接 esp_restart
} dl_valid_act_t;

typedef struct {
    bool pending;        // 还在待验证
    bool need_phone;
    bool phone_seen;
    bool rolling;        // 已经决定回滚，不再回头确认
    int64_t ui_up;       // 界面这次连续活着的起点，0 = 现在没活着
    int mark_fails, rb_fails;
    const char *why;     // 回滚原因（写进 NVS rbw，回滚后旧固件的 boot 事件报出来）
} dl_valid_t;

void dl_valid_init(dl_valid_t *v, bool pending, bool need_phone);
// now = 开机毫秒；phone_up = 手机现在连着；ui_alive = 界面活着（app_init 跑完且 LVGL 定时器 2 秒内转过）
dl_valid_act_t dl_valid_step(dl_valid_t *v, int64_t now, bool phone_up, bool ui_alive);
void dl_valid_marked(dl_valid_t *v, bool ok);
void dl_valid_rollback_failed(dl_valid_t *v);
