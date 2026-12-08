#pragma once
// devlink 里的判断逻辑，全是纯函数，主机上测 test/test_dl_auto.c：
//   BOOT 键消抖和短按/长按、10 秒内 ESP_LOGE 计数、自动标记、「安静时刻」（OTA 和 reboot 命令等它才重启）、车在不在动。
#include <stdbool.h>
#include <stdint.h>

// ---- 车速：有效且 > 3 km/h 才算在动（docs/devlink.md 第 4 节；ride_state 车速过期也算停着） ----
#define DL_MOVING_KMH 3.0f
#define DL_SPEED_STALE_MS 5000
bool dl_moving(bool src_valid, float kmh, int64_t speed_ms, int64_t now);

// ---- 安静时刻：三条都不占才能重启（2026-12-08 用户定） ----
#define DL_NEAR_TURN_M 500
#define DL_TOUCH_QUIET_MS 3000
typedef struct {
    bool phone, nav_active;
    char nav_dir;           // 'A' 到达不算路口
    int nav_dist_m;
    bool popup;             // 来电、配对弹出层开着
    int64_t touch_ms;       // 最近一次碰屏，0 = 开机后没碰过
    int64_t now;
} dl_quiet_in_t;
// 返回占着的原因（"turn" / "popup" / "touch"），安静返回 NULL
const char *dl_busy(const dl_quiet_in_t *q);

// ---- BOOT 键 ----
#define DL_KEY_DEBOUNCE_MS 30    // 电平稳定这么久才认（板上还有 10K 上拉 + 100nF，原理图 R7/C14）
#define DL_KEY_HOLD_MS 600       // 按住超过这个算长按（录音）
#define DL_KEY_HOLD_MAX_MS 30000 // 录音最长 30 秒，到点自动结束，松手前不再出事件
typedef enum { DL_KEY_NONE, DL_KEY_SHORT, DL_KEY_HOLD_START, DL_KEY_HOLD_END } dl_key_ev_t;
typedef struct {
    bool raw, down;          // 最近一次原始电平、消抖后的状态
    int64_t raw_ms;          // 原始电平最近一次变化
    int64_t down_ms;         // 消抖后按下的时刻
    bool held, capped;       // 已进入长按、长按已因到时结束
} dl_key_t;
void dl_key_init(dl_key_t *k);
dl_key_ev_t dl_key_step(dl_key_t *k, bool pressed, int64_t now);

// ---- 10 秒（或 Kconfig 设的秒数）内的错误条数：每秒推一次这一秒新增的条数 ----
#define DL_ERRWIN_MAX 60
typedef struct {
    uint16_t b[DL_ERRWIN_MAX];
    int n, pos;              // 窗口秒数、下一格
} dl_errwin_t;
void dl_errwin_init(dl_errwin_t *w, int secs);
// 推这一秒的条数，返回窗口内合计
uint32_t dl_errwin_push(dl_errwin_t *w, uint32_t n);

// ---- 自动标记 ----
typedef struct {
    uint32_t err_n;          // 窗口内 ESP_LOGE 超过这个数
    uint32_t heap_min;       // 内部堆历史最低低于这个字节数
    int64_t cooldown_ms;     // 同一原因两次自动标记至少隔这么久
} dl_auto_cfg_t;
typedef struct {
    int64_t now;
    uint32_t err_win;        // dl_errwin_push 的结果
    uint32_t heap_min;       // 内部堆历史最低
    bool phone;              // 手机连着
    bool moving;             // 这一拍车在动
    bool nav_stale;          // 导航中、手机连着，但手机超过 6 秒没发任何消息（表盘的「数据中断」，uk_nav_stale）
} dl_auto_in_t;
// 「数据中断」时车速多半也跟着过期（手机车速 5 秒作废），所以看最近这么久内在不在动
#define DL_STALE_MOVING_MS 10000
typedef struct {
    int64_t last_err_ms, last_drop_ms, last_stale_ms;
    int64_t moving_ms;       // 最近一次在动，0 = 开机后没动过
    bool stale_on;           // 这一段「数据中断」已经报过
    bool heap_done;          // 历史最低只会往下走，一次开机报一次
    bool prev_phone, prev_moving, started;
} dl_auto_t;
void dl_auto_init(dl_auto_t *a);
// 每秒调一次。要打自动标记就返回原因（"log_errors" / "heap_low" / "phone_drop_moving" / "nav_stale_moving"），否则 NULL。
// nav_stale_moving：一段「数据中断」只报一次（恢复后再中断才再报），同一原因也受冷却限制。
// 一拍只报一个原因，没报的下一拍再看。
const char *dl_auto_step(dl_auto_t *a, const dl_auto_cfg_t *cfg, const dl_auto_in_t *in);
// 开机原因要不要自动标记：panic、看门狗返回原因字符串（就是 reset 本身），其他 NULL
const char *dl_auto_boot(const char *reset);
