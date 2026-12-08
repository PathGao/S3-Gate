// devlink 主体：日志钩子、上行帧、下行命令、指标、自动标记、BOOT 键、录音、崩溃转储、新固件自检。
// 协议见 docs/devlink.md；纯逻辑在 dl_*.c，主机测试在 test/test_dl_*.c。
//
// 任务和数据流：
//   任意任务 ESP_LOGx ──hook──▶ 原样写串口；格式化进 PSRAM 行缓冲 ─锁─▶ s_log（日志环）
//   devlink 任务（核 0，优先级 3，栈在内部 RAM）每 20 ms：读 BOOT 键、执行命令、按 4 KB/s 发帧；每秒：指标、自动标记、OTA、自检
//   新固件自检要 Mac 回 e2e_ack（经 App → BLE → 命令队列），OTA 后的开机还要试连热点（dl_ota.c 的后台任务）
//   mic 任务 ──devlink_mic_feed──▶ 降采样 + μ-law ──▶ PSRAM 录音缓冲（只有它写，devlink 任务停录后读）
//   NimBLE 主机任务 ──devlink_on_cmd──▶ 命令队列 ──▶ devlink 任务解析执行
#include "devlink.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "ble.h"
#include "disp.h"
#include "dl_auto.h"
#include "dl_cfgcheck.h"
#include "dl_cmd.h"
#include "dl_evfmt.h"
#include "dl_frame.h"
#include "dl_logq.h"
#include "dl_priv.h"
#include "dl_ota_key.h"   // 构建时生成在 build 目录（CMakeLists.txt），不进 git
#include "dl_ring.h"
#include "dl_sig.h"
#include "dl_snap.h"
#include "dl_ulaw.h"
#include "dl_valid.h"
#include "driver/gpio.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_core_dump.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs.h"
#include "ride_state.h"

static const char *TAG = "devlink";

#define LOOP_MS 20
#define TASK_STACK 4608      // 内部 RAM：这个任务要读写 flash（NVS、崩溃转储、设启动分区），栈不能在 PSRAM
#define TASK_PRIO 3          // 低于推屏（6）、level/sys（4），高于 mic（2）
#define EV_RING (8 * 1024)
#define MET_RING (16 * 1024) // 一条约 200 字节，没连手机时存约 6 分钟
#define METRIC_MS 5000
#define MARK_BACK_MS 60000   // 标记前后各 60 秒的日志优先发
#define MARK_FWD_MS 60000
#define BOOT_KEY GPIO_NUM_0
#define AUD_RATE 8000
#define AUD_MAX (30 * AUD_RATE)   // 30 秒 μ-law，240 KB PSRAM，录的时候才申请
#define NAV_STALE_MS 6000   // 同 main/dials/uk.h 的 UK_STALE_MS：导航中这么久没收到手机消息，表盘显示「数据中断」
#define CMD_Q 4
#define CMD_MAX 512

int64_t dl_now_ms(void) { return esp_timer_get_time() / 1000; }

// ======================= 环形缓冲和锁 =======================
// 三个环（日志、事件、指标）共用一把自旋锁。临界区里只有 memcpy 几百字节进 PSRAM、改几个下标，几微秒。
// 用自旋锁不用互斥量：日志钩子可能在任何任务里被调，自旋锁不会让出 CPU、不会和优先级继承纠缠；
// 写 flash 期间（cache 关）另一个核停在 IRAM 里，不会有人正拿着这把锁去碰 PSRAM。
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static dl_ring_t s_log, s_ev, s_met;
static dl_logq_t s_logq;
static dl_cursor_t s_ev_cur, s_met_cur;
static atomic_bool s_on;

static void ring_put(dl_ring_t *r, const char *text, size_t n)
{
    uint32_t ms = (uint32_t)dl_now_ms();
    taskENTER_CRITICAL(&s_mux);
    dl_ring_put(r, ms, text, n);
    taskEXIT_CRITICAL(&s_mux);
}

void dl_event(const char *fmt, ...)
{
    if (!atomic_load(&s_on)) return;
    char b[224];   // 调用方是 devlink 任务（栈 4.5 KB）和 OTA 下载任务（6 KB），放得下
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if ((size_t)n >= sizeof b) n = sizeof b - 1;
    ring_put(&s_ev, b, (size_t)n);
}

static void ota_ev(uint32_t sid, const char *st, const char *ext)
{
    if (!atomic_load(&s_on)) return;
    char b[224];
    int n = dl_fmt_ota(b, sizeof b, sid, st, ext);
    if (n > 0 && (size_t)n < sizeof b) ring_put(&s_ev, b, (size_t)n);
}

void dl_ota_event(uint32_t sid, const char *st) { ota_ev(sid, st, ""); }

void dl_ota_eventf(uint32_t sid, const char *st, const char *extfmt, ...)
{
    char ext[96];
    va_list ap;
    va_start(ap, extfmt);
    int n = vsnprintf(ext, sizeof ext, extfmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= sizeof ext) return;
    ota_ev(sid, st, ext);
}

// ======================= 日志钩子 =======================
// esp_log 每打一行调一次 vprintf（v1 日志：一次调用 = 一行，含 "I (ms) tag: " 前缀和换行）。
// 0. 先看环境：中断里、或调度器没在跑（没启动、被挂起）时，只用 ROM 的 esp_rom_vprintf 原样输出就返回，
//    不调原来的 vprintf（newlib 的 vprintf 要拿 stdio 锁，中断打断了持锁的任务时会卡死或断言），也不碰环。
//    同 Log V2 在受限环境的做法（esp_log_util_is_constrained）。
// 1. 原样交给原来的 vprintf（USB 串口输出和以前逐字节相同）。
// 2. 再用 va_copy 的副本 vsnprintf 进一块 PSRAM 行缓冲，写进日志环。
// 为什么安全：
// - 栈：行缓冲不在调用方的栈上（有的任务栈只有 3 KB）。vsnprintf 自己的栈用量和第 1 步的 vprintf 相当、而且是先后调用不叠加，
//   所以调用方的栈峰值基本不变，只多钩子本身几十字节。
// - 行缓冲：LINES 块，用原子位图认领，不拿锁；同时打日志的任务超过 LINES 个时这一行只进串口、不进环（计数 s_line_drop）。
// - 锁：第 0 步已经把中断和调度器不在跑的情况挡在外面，后面才会去拿 s_mux。
//   （钩子在 devlink_start 里才装，那时调度器早就在跑；ESP_DRAM_LOG/ESP_EARLY_LOG 走 ROM printf，本来不经过这里。）
// - 安装：s_prev_vprintf 先存好、再把钩子发布出去（devlink_start），别的核一看到钩子，prev 就已经有效。
// - 递归：钩子和它调用的 dl_ring_put 都不打日志。
#define LINES 4
#define LINE_CAP 256
EXT_RAM_BSS_ATTR static char s_line[LINES][LINE_CAP];
static atomic_uint s_line_busy, s_line_drop, s_err_lines;
static _Atomic(vprintf_like_t) s_prev_vprintf;

static int log_hook(const char *fmt, va_list ap)
{
    if (xPortInIsrContext() || xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) return esp_rom_vprintf(fmt, ap);
    vprintf_like_t prev = atomic_load_explicit(&s_prev_vprintf, memory_order_acquire);
    va_list cp;
    va_copy(cp, ap);
    int r = prev ? prev(fmt, ap) : vprintf(fmt, ap);
    if (atomic_load(&s_on)) {
        unsigned busy = atomic_load(&s_line_busy);
        int k = -1;
        for (int i = 0; i < LINES && k < 0; i++) {
            if (busy & (1u << i)) continue;
            if (atomic_compare_exchange_strong(&s_line_busy, &busy, busy | (1u << i))) k = i;
            else i = -1;   // 位图被别人改了，按新值从头找
        }
        if (k < 0) {
            atomic_fetch_add(&s_line_drop, 1);
        } else {
            char *b = s_line[k];
            int n = vsnprintf(b, LINE_CAP, fmt, cp);
            if (n > 0) {
                if (n >= LINE_CAP) n = LINE_CAP - 1;
                while (n > 0 && (b[n - 1] == '\n' || b[n - 1] == '\r')) n--;
                if (n >= 3 && b[0] == 'E' && b[1] == ' ' && b[2] == '(') atomic_fetch_add(&s_err_lines, 1);
                if (n > 0) ring_put(&s_log, b, (size_t)n);
            }
            atomic_fetch_and(&s_line_busy, ~(1u << k));
        }
    }
    va_end(cp);
    return r;
}

// ======================= NVS 小工具 =======================
static uint32_t nvs_u32(const char *key, uint32_t def)
{
    nvs_handle_t h;
    uint32_t v = def;
    if (nvs_open(DL_NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u32(h, key, &v);
        nvs_close(h);
    }
    return v;
}

static bool nvs_has_u32(const char *key, uint32_t *v)
{
    nvs_handle_t h;
    bool ok = false;
    if (nvs_open(DL_NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        ok = nvs_get_u32(h, key, v) == ESP_OK;
        nvs_close(h);
    }
    return ok;
}

static void nvs_put_u32(const char *key, uint32_t v)
{
    nvs_handle_t h;
    if (nvs_open(DL_NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u32(h, key, v);
    nvs_commit(h);
    nvs_close(h);
}

static bool nvs_str(const char *key, char *dst, size_t cap)
{
    nvs_handle_t h;
    bool ok = false;
    if (nvs_open(DL_NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        size_t n = cap;
        ok = nvs_get_str(h, key, dst, &n) == ESP_OK;
        nvs_close(h);
    }
    if (!ok && cap) dst[0] = 0;
    return ok;
}

static void nvs_put_str(const char *key, const char *v)
{
    nvs_handle_t h;
    if (nvs_open(DL_NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    if (v) nvs_set_str(h, key, v);
    else nvs_erase_key(h, key);
    nvs_commit(h);
    nvs_close(h);
}

// ======================= 开机快进和重启标记 =======================
// 跨固件版本要读到（旧固件写、新固件读，或回滚后旧固件读），所以放 NVS，不放 RTC 内存（两个版本的 RTC 变量地址不一样）。
//   qb   u32 1 = 下次开机是 devlink 发起的重启，跳过主页倒数（读完就清）
//   ph   u32 1 = 重启前手机连着（新固件自检要求 90 秒内重新连上）
//   tgt  str 要切去的分区名（新固件自检通过后清；开机时跑的不是它 = 被回滚了）
//   sid  u32 切过去的那次 OTA 会话号（和 tgt 一起写、一起清；OTA 后第一次开机的 boot 事件和 valid 事件带上它）
//   rbw  str 新固件自己要求回滚的原因（写给回滚后的旧固件报在 boot 事件里）
static int s_qb = -1;   // -1 没读过

bool devlink_quick_boot(void)
{
    if (s_qb < 0) s_qb = nvs_u32("qb", 0) == 1;
    return s_qb == 1;
}

void dl_before_restart(const char *ota_label, uint32_t sid)
{
    nvs_put_u32("qb", 1);
    nvs_put_u32("ph", ble_phone_mtu() > 0);
    if (ota_label) {
        nvs_put_str("tgt", ota_label);
        nvs_put_u32("sid", sid);
    }
}

// ======================= 指标用的快照、安静时刻 =======================
EXT_RAM_BSS_ATTR static ride_state_t s_rs;   // 一秒拷一次（几 KB），放 PSRAM，只在 devlink 任务里读

#define POPUP_CALL_MS 120000   // 同 app.h 的 POPUP_CALL_TIMEOUT_MS：来电 2 分钟没新消息弹出层收起

static const char *busy_now(int64_t now)
{
    dl_quiet_in_t q = {
        .phone = s_rs.phone_connected,
        .nav_active = s_rs.nav_active,
        .nav_dir = s_rs.nav_dir,
        .nav_dist_m = s_rs.nav_dist_m,
        .popup = s_rs.pair_state != 0 ||
                 (s_rs.call_on && s_rs.phone_connected && now - s_rs.call_seen_ms < POPUP_CALL_MS),
        .touch_ms = dl_ui_touch_ms(),
        .now = now,
    };
    return dl_busy(&q);
}

static bool moving_now(int64_t now)
{
    return dl_moving(s_rs.speed_src != SPD_NONE, s_rs.speed_kmh, s_rs.speed_ms, now);
}

// ======================= 标记 =======================
static uint32_t mark_new(void)
{
    // 编号存 NVS，重启不重号（Mac 端按编号挂语音和日志窗口）
    uint32_t id = nvs_u32("mark", 0) + 1;
    nvs_put_u32("mark", id);
    return id;
}

// why = NULL：人打的（BOOT 键、mark 命令）；否则自动标记
static uint32_t do_mark(const char *why)
{
    uint32_t id = mark_new();
    uint32_t now = (uint32_t)dl_now_ms();
    if (why) dl_event("{\"ev\":\"auto_mark\",\"id\":%lu,\"why\":\"%s\",\"t\":%lu}", (unsigned long)id, why,
                      (unsigned long)now);
    else dl_event("{\"ev\":\"mark\",\"id\":%lu,\"t\":%lu}", (unsigned long)id, (unsigned long)now);
    taskENTER_CRITICAL(&s_mux);
    dl_logq_mark(&s_logq, &s_log, now, MARK_BACK_MS, MARK_FWD_MS);
    taskEXIT_CRITICAL(&s_mux);
    ESP_LOGI(TAG, "%s #%lu%s%s", why ? "自动标记" : "标记", (unsigned long)id, why ? " " : "", why ? why : "");
    if (!why) dl_ui_mark(id);   // 自动标记不打扰人
    return id;
}

// ======================= 录音 =======================
// mic 任务是录音缓冲唯一的写者；devlink 任务开录、停录、上传。停录时先清 s_rec_on，再等 mic 任务退出 feed（s_feeding），
// 之后长度就不会再变。两个标志都是顺序一致的原子量：feed 先置 s_feeding 再看 s_rec_on，停录先清 s_rec_on 再看 s_feeding，
// 不会两边都没看见对方。
enum { AUD_IDLE, AUD_REC, AUD_UP };
static int s_aud_st;
static uint8_t *s_aud;          // PSRAM，AUD_MAX 字节
static atomic_bool s_rec_on, s_feeding;
static atomic_uint s_aud_len;
static int16_t s_aud_prev;
static uint32_t s_aud_id, s_aud_off;
static int64_t s_aud_t0;
static bool s_aud_end;          // 数据发完了，还差 AUDIO_END

bool devlink_mic_wanted(void) { return atomic_load(&s_rec_on); }

bool devlink_mic_feed(const int16_t *pcm, size_t n)
{
    atomic_store(&s_feeding, true);
    if (!atomic_load(&s_rec_on)) {
        atomic_store(&s_feeding, false);
        return false;
    }
    uint32_t len = atomic_load(&s_aud_len);
    for (size_t i = 0; i + 1 < n && len < AUD_MAX; i += 2) {
        int16_t y;
        dl_down2(pcm + i, 2, &s_aud_prev, &y);
        s_aud[len++] = dl_ulaw_enc(y);
    }
    atomic_store(&s_aud_len, len);
    atomic_store(&s_feeding, false);
    return true;
}

static void rec_start(void)
{
    if (s_aud_st != AUD_IDLE) {   // 上一段还没传完：只打标记，不覆盖
        ESP_LOGW(TAG, "上一段语音还没传完，这次只打标记");
        do_mark(NULL);
        return;
    }
    s_aud = heap_caps_malloc(AUD_MAX, MALLOC_CAP_SPIRAM);
    if (!s_aud) {
        ESP_LOGW(TAG, "录音缓冲申请不到，这次只打标记");
        do_mark(NULL);
        return;
    }
    s_aud_id = do_mark(NULL);
    s_aud_prev = 0;
    atomic_store(&s_aud_len, 0);
    s_aud_t0 = dl_now_ms();
    s_aud_st = AUD_REC;
    atomic_store(&s_rec_on, true);
    dl_ui_rec(0);
}

static void rec_stop(void)
{
    if (s_aud_st != AUD_REC) return;
    atomic_store(&s_rec_on, false);
    while (atomic_load(&s_feeding)) vTaskDelay(1);
    uint32_t len = atomic_load(&s_aud_len);
    dl_ui_rec(-1);
    dl_event("{\"ev\":\"voice\",\"id\":%lu,\"bytes\":%lu,\"ms\":%lu}", (unsigned long)s_aud_id, (unsigned long)len,
             (unsigned long)(len * 1000 / AUD_RATE));
    ESP_LOGI(TAG, "录音 #%lu：%lu 字节（按住 %lld ms）", (unsigned long)s_aud_id, (unsigned long)len,
             (long long)(dl_now_ms() - s_aud_t0));
    s_aud_off = 0;
    s_aud_end = false;
    s_aud_st = AUD_UP;
}

// ======================= 截屏 =======================
// 自动标记（开机那种除外）和 snap 命令各截一张：读已经交给推送任务的那块帧缓冲（disp_snap，不等 LVGL），
// 缩一半、行程编码（dl_snap.h）进 PSRAM，和语音一样低优先级分块上传。一次只留一张，上一张没传完就不截
static uint8_t *s_snap;         // PSRAM，DL_SNAP_CAP 字节，截的时候才申请，传完释放
static uint32_t s_snap_len, s_snap_id, s_snap_off;
static int s_snap_w;

static void snap_fn(const uint16_t *fb, int w, void *ctx)
{
    s_snap_w = w;
    s_snap_len = (uint32_t)dl_snap_pack(fb, w, s_snap, DL_SNAP_CAP(w));
}

static void take_snap(uint32_t id, const char *why)
{
    if (s_snap) {
        ESP_LOGW(TAG, "上一张截图还没传完，#%lu 不截", (unsigned long)id);
        return;
    }
    s_snap = heap_caps_malloc(DL_SNAP_CAP(466), MALLOC_CAP_SPIRAM);   // 466 = 屏宽（disp.c 的 W）
    if (!s_snap) {
        ESP_LOGW(TAG, "截图缓冲申请不到，#%lu 不截", (unsigned long)id);
        return;
    }
    int64_t t0 = esp_timer_get_time();
    s_snap_len = 0;
    if (!disp_snap(snap_fn, NULL) || !s_snap_len) {
        free(s_snap);
        s_snap = NULL;
        ESP_LOGW(TAG, "#%lu 截图失败（还没画过或缓冲不够）", (unsigned long)id);
        return;
    }
    s_snap_id = id;
    s_snap_off = 0;
    dl_event("{\"ev\":\"snap\",\"id\":%lu,\"bytes\":%lu,\"why\":\"%s\"}", (unsigned long)id,
             (unsigned long)s_snap_len, why);
    ESP_LOGI(TAG, "截图 #%lu：%lu 字节，%lld ms", (unsigned long)id, (unsigned long)s_snap_len,
             (long long)(esp_timer_get_time() - t0) / 1000);
}

// ======================= 崩溃转储 =======================
enum { CD_NONE, CD_UP, CD_SENT };
static int s_cd_st;
static size_t s_cd_addr, s_cd_size;
static uint32_t s_cd_off;
static char s_cd_fw[17];

static void cd_init(void)
{
    if (esp_core_dump_image_check() != ESP_OK) return;
    if (esp_core_dump_image_get(&s_cd_addr, &s_cd_size) != ESP_OK || !s_cd_size) return;
    esp_core_dump_summary_t *sum = heap_caps_malloc(sizeof *sum, MALLOC_CAP_SPIRAM);
    if (sum && esp_core_dump_get_summary(sum) == ESP_OK) snprintf(s_cd_fw, sizeof s_cd_fw, "%.16s", (char *)sum->app_elf_sha256);
    else snprintf(s_cd_fw, sizeof s_cd_fw, "%.16s", esp_app_get_elf_sha256_str());
    free(sum);
    s_cd_st = CD_UP;
    s_cd_off = 0;
    dl_event("{\"ev\":\"coredump\",\"bytes\":%lu}", (unsigned long)s_cd_size);
    ESP_LOGW(TAG, "有崩溃转储 %u 字节（fw %s），等手机连上上传", (unsigned)s_cd_size, s_cd_fw);
}

// ======================= 新固件自检 =======================
// 判定在 dl_valid.c（主机测试 test/test_dl_valid.c），这里只调 esp_ota_* 并报结果。
static dl_valid_t s_valid;
static bool s_has_sid;          // OTA 后第一次开机，NVS 里有会话号
static uint32_t s_ota_sid;

static const char *reset_str(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON: return "poweron";
    case ESP_RST_EXT: return "ext";
    case ESP_RST_SW: return "sw";
    case ESP_RST_PANIC: return "panic";
    case ESP_RST_INT_WDT: return "int_wdt";
    case ESP_RST_TASK_WDT: return "task_wdt";
    case ESP_RST_WDT: return "wdt";
    case ESP_RST_DEEPSLEEP: return "deepsleep";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_SDIO: return "sdio";
    case ESP_RST_USB: return "usb";
    case ESP_RST_JTAG: return "jtag";
    case ESP_RST_EFUSE: return "efuse";
    case ESP_RST_PWR_GLITCH: return "pwr_glitch";
    case ESP_RST_CPU_LOCKUP: return "cpu_lockup";
    default: return "unknown";
    }
}

static const char *ota_state_str(esp_ota_img_states_t s)
{
    switch (s) {
    case ESP_OTA_IMG_NEW: return "new";
    case ESP_OTA_IMG_PENDING_VERIFY: return "pending_verify";
    case ESP_OTA_IMG_VALID: return "valid";
    case ESP_OTA_IMG_INVALID: return "invalid";
    case ESP_OTA_IMG_ABORTED: return "aborted";
    default: return "undefined";
    }
}

static void boot_report(void)
{
    const char *rst = reset_str(esp_reset_reason());
    const esp_partition_t *run = esp_ota_get_running_partition();
    esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
    bool has_st = run && esp_ota_get_state_partition(run, &st) == ESP_OK;
    bool pending = has_st && st == ESP_OTA_IMG_PENDING_VERIFY;
    dl_valid_init(&s_valid, pending, nvs_u32("ph", 0) == 1);

    // 回滚判断：上次切去 tgt，现在跑的不是它
    char tgt[17], rbw[48] = "";
    bool rolled = false;
    if (nvs_str("tgt", tgt, sizeof tgt) && run) {
        bool sid_ok = nvs_has_u32("sid", &s_ota_sid);
        if (strcmp(tgt, run->label) != 0) {
            rolled = true;
            if (!nvs_str("rbw", rbw, sizeof rbw)) snprintf(rbw, sizeof rbw, "boot_failed");   // 新固件没跑到自检就重启了
            s_has_sid = sid_ok;
            nvs_put_str("tgt", NULL);
            nvs_put_str("rbw", NULL);
            nvs_put_str("sid", NULL);
        } else if (pending) {
            s_has_sid = sid_ok;   // 新固件第一次开机：tgt、sid 留到自检通过再清
        } else {
            nvs_put_str("tgt", NULL);   // 跑的就是 tgt、也已确认过（确认后没来得及清就断电）：过期的记录
            nvs_put_str("sid", NULL);
        }
    }
    // 待验证的新固件都要端到端确认（sid 没有就是 0）；WiFi OTA 之后的开机（有 sid）还要连上热点。USB 刷的不是待验证，不走自检
    if (pending) dl_valid_require(&s_valid, s_has_sid ? s_ota_sid : 0, s_has_sid);
    if (s_qb == 1 || nvs_u32("qb", 0)) nvs_put_u32("qb", 0);
    nvs_put_u32("ph", 0);

    dl_boot_t b = {
        .reset = rst,
        .fw = esp_app_get_elf_sha256_str(),
        .ota_state = has_st ? ota_state_str(st) : "factory",
        .part = run ? run->label : "?",
        .rollback = rolled ? rbw : NULL,
        .has_sid = s_has_sid,
        .sid = s_ota_sid,
    };
    char ev[224];
    int n = dl_fmt_boot(ev, sizeof ev, &b);
    if (n > 0 && (size_t)n < sizeof ev) ring_put(&s_ev, ev, (size_t)n);
    ESP_LOGI(TAG, "开机：reset %s，%s %s%s%s", rst, b.part, has_st ? b.ota_state : "-", rolled ? "，被回滚：" : "",
             rolled ? rbw : "");
    if (rolled) s_has_sid = false;   // 回滚后的旧固件只在 boot 事件里报一次
    const char *why = dl_auto_boot(rst);
    if (why) do_mark(why);
}

static void validity_tick(int64_t now)
{
    // 「界面起来」= app_init 跑完（它把 ui_mode 写进 ride_state）而且 LVGL 定时器还在转（2 秒内跑过）。
    // 只看定时器不够：devlink_start 在 app_init 之前，app_init 卡死时定时器可能已经跑过一次
    bool alive = now - dl_ui_alive_ms() < 2000 && s_rs.ui_mode >= 0;
    int w = dl_otax_wifi_result();
    if (w >= 0) dl_valid_wifi_done(&s_valid, w == 1, now);
    esp_err_t e;
    switch (dl_valid_step(&s_valid, now, ble_phone_mtu() > 0, alive)) {
    case DL_VALID_E2E_REQ:
        dl_event("{\"ev\":\"e2e\",\"sid\":%lu}", (unsigned long)s_valid.sid);
        break;
    case DL_VALID_WIFI:
        ESP_LOGI(TAG, "自检：收到 Mac 的确认，试连热点（第 %d 次）", s_valid.wifi_tries);
        if (!dl_otax_wifi_check()) dl_valid_wifi_done(&s_valid, false, now);
        break;
    case DL_VALID_MARK:
        e = esp_ota_mark_app_valid_cancel_rollback();
        if (e != ESP_OK) {   // 没写成：不清 tgt、不报 valid，下一秒重试，连续失败由 dl_valid 转回滚
            ESP_LOGE(TAG, "新固件自检通过，但写确认失败：%s", esp_err_to_name(e));
            dl_ota_eventf(s_ota_sid, "selftest_err", ",\"step\":\"mark\",\"err\":\"%s\"", esp_err_to_name(e));
            dl_valid_marked(&s_valid, false);
            break;
        }
        ESP_LOGI(TAG, "新固件自检通过");
        nvs_put_str("tgt", NULL);
        nvs_put_str("sid", NULL);
        // 各项满足的开机毫秒（-1 = 不要求），用来调 dl_valid.h 里的时间窗口
        if (s_has_sid)
            dl_event("{\"ev\":\"valid\",\"sid\":%lu,\"phone_ms\":%lld,\"ack_ms\":%lld,\"wifi_ms\":%lld}",
                     (unsigned long)s_ota_sid, (long long)s_valid.phone_ms, (long long)s_valid.ack_ms,
                     (long long)s_valid.wifi_ms);
        else
            dl_event("{\"ev\":\"valid\",\"phone_ms\":%lld,\"ack_ms\":%lld}", (long long)s_valid.phone_ms,
                     (long long)s_valid.ack_ms);
        dl_valid_marked(&s_valid, true);
        break;
    case DL_VALID_ROLLBACK:
        ESP_LOGE(TAG, "新固件自检没通过（%s）：回滚", s_valid.why);
        nvs_put_str("rbw", s_valid.why);
        dl_before_restart(NULL, 0);
        e = esp_ota_mark_app_invalid_rollback_and_reboot();   // 成功不返回
        ESP_LOGE(TAG, "回滚失败：%s，下一秒重试", esp_err_to_name(e));
        dl_ota_eventf(s_ota_sid, "selftest_err", ",\"step\":\"rollback\",\"err\":\"%s\"", esp_err_to_name(e));
        dl_valid_rollback_failed(&s_valid);
        break;
    case DL_VALID_RESTART:
        // 回滚 API 一直失败：不确认就重启，待验证的镜像会被 bootloader 标成 aborted、退回旧版本
        ESP_LOGE(TAG, "回滚接口一直失败，直接重启");
        dl_flush_events(1000);
        esp_restart();
        break;
    default:
        break;
    }
}

// ======================= 命令 =======================
static QueueHandle_t s_cmd_q;
static bool s_reboot_req;

typedef struct {
    uint16_t n;
    char s[CMD_MAX];
} cmd_item_t;

void devlink_on_cmd(const char *json, size_t n)
{
    if (!s_cmd_q || n == 0) return;
    static cmd_item_t it;   // 只在 NimBLE 主机任务里用
    if (n > sizeof it.s) n = sizeof it.s;
    it.n = (uint16_t)n;
    memcpy(it.s, json, n);
    if (xQueueSend(s_cmd_q, &it, 0) != pdTRUE) ESP_LOGW(TAG, "命令队列满，丢掉一条");
}

static void ack(const char *op) { dl_event("{\"ev\":\"ack\",\"op\":\"%s\"}", op); }
static void reject(const char *op, const char *why)
{
    dl_event("{\"ev\":\"reject\",\"op\":\"%s\",\"reason\":\"%s\"}", op[0] ? op : "?", why);
}

static void run_cmd(const cmd_item_t *it)
{
    static dl_cmd_t c;   // 600 多字节，不放栈上
    const char *e = dl_cmd_parse(it->s, it->n, &c);
    if (e) {
        ESP_LOGW(TAG, "命令拒绝：%s（%.*s）", e, it->n > 80 ? 80 : it->n, it->s);
        reject(c.opname, e);
        return;
    }
    switch (c.op) {
    case DL_CMD_MARK:
        do_mark(NULL);
        ack(c.opname);
        break;
    case DL_CMD_SNAP:
        if (s_snap) {
            reject(c.opname, "busy");
            break;
        }
        take_snap(mark_new(), "cmd");   // 编号和标记共用一个计数器，Mac 端按编号存，不会撞
        if (s_snap) ack(c.opname);
        else reject(c.opname, "snap");
        break;
    case DL_CMD_LOGS:
        esp_log_level_set(c.tag[0] ? c.tag : "*", (esp_log_level_t)c.level);
        ESP_LOGI(TAG, "日志级别 %s = %d", c.tag[0] ? c.tag : "*", c.level);
        ack(c.opname);
        break;
    case DL_CMD_REBOOT:
        s_reboot_req = true;   // 等安静时刻（devlink_task 每秒看）
        ack(c.opname);
        break;
    case DL_CMD_WIFI: {
        nvs_handle_t h;
        if (nvs_open(DL_NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
            reject(c.opname, "nvs");
            break;
        }
        nvs_set_str(h, "ssid", c.ssid);
        nvs_set_str(h, "pass", c.pass);
        nvs_commit(h);
        nvs_close(h);
        ESP_LOGI(TAG, "存了热点 %s", c.ssid);
        ack(c.opname);
        break;
    }
    case DL_CMD_OTA:
        // BLE 写入不认证，附近谁都能发：只认带对签名的（dl_sig.h）。拒绝也带 sid，Mac 好对上是哪一轮
        if (!dl_ota_sig_ok(DL_OTA_KEY, &c)) e = "sig";
        else e = dl_otax_start(&c);
        if (e) {
            ESP_LOGW(TAG, "ota 会话 %lu 拒绝：%s", (unsigned long)c.sid, e);
            dl_event("{\"ev\":\"reject\",\"op\":\"ota\",\"reason\":\"%s\",\"sid\":%lu}", e, (unsigned long)c.sid);
        } else {
            ack(c.opname);
        }
        break;
    case DL_CMD_E2E_ACK: {
        // 不验签：只能让已经验过签、正在自检的固件转正，或让验过签、待切换的固件知道 Mac 在线（docs/devlink.md 第 4 节）。
        // 两边按 sid 分：先给自检，自检不要再给待切换的 OTA；都不收时报更具体的那个原因
        int64_t now = dl_now_ms();
        if (!(e = dl_valid_e2e_ack(&s_valid, c.sid, now))) {
            ESP_LOGI(TAG, "自检：收到 Mac 的端到端确认（sid %lu）", (unsigned long)c.sid);
            ack(c.opname);
            break;
        }
        const char *e2 = dl_otax_mac_ack(c.sid, now);
        if (!e2) {
            ESP_LOGI(TAG, "待切换：Mac 在线（sid %lu）", (unsigned long)c.sid);
            ack(c.opname);
        } else {
            reject(c.opname, strcmp(e, "idle") ? e : e2);
        }
        break;
    }
    case DL_CMD_OTA_CANCEL:
        if (dl_otax_cancel()) ack(c.opname);
        else reject(c.opname, "idle");
        break;
    case DL_CMD_CD_ACK:
        if (s_cd_st == CD_NONE) {
            reject(c.opname, "no coredump");
            break;
        }
        esp_core_dump_image_erase();
        s_cd_st = CD_NONE;
        ESP_LOGI(TAG, "崩溃转储已确认，擦掉");
        ack(c.opname);
        break;
    default:
        reject(c.opname, "unknown op");
        break;
    }
}

// ======================= 发送 =======================
EXT_RAM_BSS_ATTR static uint8_t s_frame[520];
EXT_RAM_BSS_ATTR static char s_pay[520];
EXT_RAM_BSS_ATTR static char s_rec[DL_REC_MAX + 1];
static uint8_t s_cd_buf[256];   // 读 flash 的缓冲放内部 RAM
static uint16_t s_seq[DL_T_N];
static dl_pace_t s_pace;
static uint32_t s_skip_big;     // 一条事件/指标比一帧还长，跳过的条数

#define MAP_QUIET_MS 2000   // App 2 秒内发过地图块，语音和转储让路

static bool send(uint8_t type, const void *p, size_t n, bool low, int64_t now)
{
    bool map_busy = low && now - ble_phone_bulk_ms() < MAP_QUIET_MS;
    if (!dl_pace_take(&s_pace, now, DL_HDR + n, low, map_busy)) return false;
    size_t len = dl_frame_put(s_frame, type, s_seq[type], p, n);
    if (!ble_phone_bin(s_frame, len)) {
        dl_pace_refund(&s_pace, len);
        return false;
    }
    s_seq[type]++;
    return true;
}

// 从事件/指标环发一条（一条 JSON 一帧）。返回 1 发了、0 没有可发的、-1 发不出去
static int send_ring(dl_ring_t *r, dl_cursor_t *cur, uint8_t type, size_t cap, int64_t now)
{
    for (;;) {
        dl_cursor_t c = *cur;
        uint32_t seq, ms, lost;
        taskENTER_CRITICAL(&s_mux);
        bool got = dl_ring_next(r, &c, &seq, &ms, s_rec, sizeof s_rec, &lost);
        taskEXIT_CRITICAL(&s_mux);
        if (!got) return 0;
        if (lost) ESP_LOGW(TAG, "type %u 没发出去就被覆盖 %lu 条", type, (unsigned long)lost);
        size_t n = strlen(s_rec);
        if (n > cap) {   // MTU 太小放不下：跳过，不卡住后面的
            s_skip_big++;
            *cur = c;
            continue;
        }
        if (!send(type, s_rec, n, false, now)) return -1;
        *cur = c;
        return 1;
    }
}

static int send_log(size_t cap, int64_t now)
{
    dl_logq_t nx;
    taskENTER_CRITICAL(&s_mux);
    dl_logq_tidy(&s_logq, &s_log, (uint32_t)now);
    size_t n = dl_logq_pack(&s_logq, &nx, &s_log, (uint32_t)now, s_pay, cap, s_rec, sizeof s_rec);
    taskEXIT_CRITICAL(&s_mux);
    if (!n) return 0;
    if (!send(DL_T_LOG, s_pay, n, false, now)) return -1;
    // 发出去以后才前移游标。游标（s_logq）只有这个任务改（打标记也在这个任务里），pack 和这里之间日志钩子只往环里写，
    // 写满覆盖了也没关系：dl_ring_next 发现游标落后会从最老的读并报 lost
    taskENTER_CRITICAL(&s_mux);
    dl_logq_commit(&s_logq, &nx);
    taskEXIT_CRITICAL(&s_mux);
    return 1;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static int send_audio(size_t cap, int64_t now)
{
    if (s_aud_st != AUD_UP || cap <= 8) return 0;
    uint32_t len = atomic_load(&s_aud_len);
    if (s_aud_off < len) {
        size_t n = cap - 8;
        if (n > len - s_aud_off) n = len - s_aud_off;
        put32((uint8_t *)s_pay, s_aud_id);
        put32((uint8_t *)s_pay + 4, s_aud_off);
        memcpy(s_pay + 8, s_aud + s_aud_off, n);
        if (!send(DL_T_AUDIO, s_pay, 8 + n, true, now)) return -1;
        s_aud_off += (uint32_t)n;
        return 1;
    }
    int n = snprintf(s_pay, cap, "{\"id\":%lu,\"bytes\":%lu,\"rate\":%d,\"fmt\":\"ulaw\"}", (unsigned long)s_aud_id,
                     (unsigned long)len, AUD_RATE);
    if (n <= 0 || (size_t)n >= cap || !send(DL_T_AUDIO_END, s_pay, (size_t)n, true, now)) return -1;
    free(s_aud);
    s_aud = NULL;
    s_aud_st = AUD_IDLE;
    return 1;
}

static int send_snap(size_t cap, int64_t now)
{
    if (!s_snap || cap <= 8) return 0;
    if (s_snap_off < s_snap_len) {
        size_t n = cap - 8;
        if (n > s_snap_len - s_snap_off) n = s_snap_len - s_snap_off;
        put32((uint8_t *)s_pay, s_snap_id);
        put32((uint8_t *)s_pay + 4, s_snap_off);
        memcpy(s_pay + 8, s_snap + s_snap_off, n);
        if (!send(DL_T_SNAP, s_pay, 8 + n, true, now)) return -1;
        s_snap_off += (uint32_t)n;
        return 1;
    }
    int h = s_snap_w / 2;
    int n = snprintf(s_pay, cap, "{\"id\":%lu,\"bytes\":%lu,\"w\":%d,\"h\":%d,\"fmt\":\"rle565\"}",
                     (unsigned long)s_snap_id, (unsigned long)s_snap_len, h, h);
    if (n <= 0 || (size_t)n >= cap || !send(DL_T_SNAP_END, s_pay, (size_t)n, true, now)) return -1;
    free(s_snap);
    s_snap = NULL;
    return 1;
}

static int send_core(size_t cap, int64_t now)
{
    if (s_cd_st != CD_UP || cap <= 4) return 0;
    if (s_cd_off < s_cd_size) {
        size_t n = cap - 4;
        if (n > sizeof s_cd_buf) n = sizeof s_cd_buf;
        if (n > s_cd_size - s_cd_off) n = s_cd_size - s_cd_off;
        if (esp_flash_read(NULL, s_cd_buf, s_cd_addr + s_cd_off, n) != ESP_OK) {
            ESP_LOGE(TAG, "读崩溃转储失败，不传了");
            s_cd_st = CD_SENT;
            return 0;
        }
        put32((uint8_t *)s_pay, s_cd_off);
        memcpy(s_pay + 4, s_cd_buf, n);
        if (!send(DL_T_CORE, s_pay, 4 + n, true, now)) return -1;
        s_cd_off += (uint32_t)n;
        return 1;
    }
    int n = snprintf(s_pay, cap, "{\"bytes\":%lu,\"fw\":\"%s\"}", (unsigned long)s_cd_size, s_cd_fw);
    if (n <= 0 || (size_t)n >= cap || !send(DL_T_CORE_END, s_pay, (size_t)n, true, now)) return -1;
    s_cd_st = CD_SENT;   // 等 cd_ack 才擦；没等到、手机重连时从头再传
    return 1;
}

// 一轮最多发几帧：高优先级（事件 > 指标 > 日志）先，没有了才轮到语音、截图、转储
static void pump(int64_t now)
{
    int mtu = ble_phone_mtu();
    size_t cap = dl_frame_cap(mtu);
    if (cap > sizeof s_pay) cap = sizeof s_pay;
    if (!cap) return;
    for (int i = 0; i < 8; i++) {
        int r = send_ring(&s_ev, &s_ev_cur, DL_T_EVENT, cap, now);
        if (r == 0) r = send_ring(&s_met, &s_met_cur, DL_T_METRIC, cap, now);
        if (r == 0) r = send_log(cap, now);
        if (r == 0) r = send_audio(cap, now);
        if (r == 0) r = send_snap(cap, now);
        if (r == 0) r = send_core(cap, now);
        if (r <= 0) return;
    }
}

void dl_flush_events(int max_ms)
{
    int64_t end = dl_now_ms() + max_ms;
    for (;;) {
        int64_t now = dl_now_ms();
        size_t cap = dl_frame_cap(ble_phone_mtu());
        if (cap > sizeof s_pay) cap = sizeof s_pay;
        if (!cap) return;   // 没连手机：发不出去
        int r;
        while ((r = send_ring(&s_ev, &s_ev_cur, DL_T_EVENT, cap, now)) == 1) {
        }
        if (r == 0 || now >= end) return;   // 发完了，或者到点了
        vTaskDelay(pdMS_TO_TICKS(LOOP_MS));   // 限流或协议栈缓冲满：等一会儿再发
    }
}

// ======================= 指标 =======================
static void metric(int64_t now)
{
    static const char *const MODE[] = {"moto", "bike", "car"};
    char b[256];
    int n = snprintf(b, sizeof b, "{\"t\":%lld,\"up\":%lld,\"heap\":%u,\"heap_min\":%u,\"psram\":%u", (long long)now,
                     (long long)(now / 1000), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    if (s_rs.has_cpu) n += snprintf(b + n, sizeof b - n, ",\"cpu\":%u", s_rs.cpu_pct);
    if (s_rs.speed_src != SPD_NONE) n += snprintf(b + n, sizeof b - n, ",\"spd\":%.1f", (double)s_rs.speed_kmh);
    if (s_rs.ui_mode >= 0 && s_rs.ui_mode < 3) n += snprintf(b + n, sizeof b - n, ",\"mode\":\"%s\"", MODE[s_rs.ui_mode]);
    n += snprintf(b + n, sizeof b - n, ",\"phone\":%d", s_rs.phone_connected ? 1 : 0);
    int lv_ms, push_ms;   // 这 5 秒里画屏任务一圈、送屏一帧最长几毫秒（卡顿）
    disp_take_frame_max(&lv_ms, &push_ms);
    n += snprintf(b + n, sizeof b - n, ",\"lv_max\":%d,\"push_max\":%d", lv_ms, push_ms);
    int rssi;
    if (ble_phone_rssi(&rssi)) n += snprintf(b + n, sizeof b - n, ",\"rssi\":%d", rssi);
    n += snprintf(b + n, sizeof b - n, ",\"fw\":\"%.16s\"}", esp_app_get_elf_sha256_str());
    if (n > 0 && (size_t)n < sizeof b) ring_put(&s_met, b, (size_t)n);
}

// ======================= 任务 =======================
static void devlink_task(void *arg)
{
    gpio_config_t io = {.pin_bit_mask = 1ULL << BOOT_KEY, .mode = GPIO_MODE_INPUT};
    // 只设输入，不开内部上下拉：板上 R7 10K 上拉到 3V3、C14 100nF 到地（微雪 1.75C 原理图 KEYS 一节），
    // GPIO0 是启动脚，运行时改它的上下拉不影响已经采样过的启动模式，但没必要动
    gpio_config(&io);
    dl_key_t key;
    dl_key_init(&key);
    dl_errwin_t ew;
    dl_errwin_init(&ew, CONFIG_DEVLINK_AUTO_ERR_WIN_S);
    dl_auto_t au;
    dl_auto_init(&au);
    const dl_auto_cfg_t acfg = {
        .err_n = CONFIG_DEVLINK_AUTO_ERR_N,
        .heap_min = CONFIG_DEVLINK_AUTO_HEAP_MIN_KB * 1024u,
        .cooldown_ms = CONFIG_DEVLINK_AUTO_COOLDOWN_S * 1000LL,
    };
    int64_t now = dl_now_ms(), sec_ms = now, met_ms = now;
    dl_pace_init(&s_pace, now);
    boot_report();
    cd_init();
    bool was_up = false;
    unsigned err_prev = atomic_load(&s_err_lines);
    static cmd_item_t it;

    for (;;) {
        now = dl_now_ms();
        switch (dl_key_step(&key, gpio_get_level(BOOT_KEY) == 0, now)) {
        case DL_KEY_SHORT: do_mark(NULL); break;
        case DL_KEY_HOLD_START: rec_start(); break;
        case DL_KEY_HOLD_END: rec_stop(); break;
        default: break;
        }
        if (s_aud_st == AUD_REC) dl_ui_rec((int)((now - s_aud_t0) / 1000));
        while (xQueueReceive(s_cmd_q, &it, 0) == pdTRUE) run_cmd(&it);

        bool up = ble_phone_mtu() > 0;
        if (up && !was_up) {   // 手机（重新）连上：没确认的语音、转储从头传，断开时在路上的帧可能丢了
            if (s_cd_st != CD_NONE) {
                s_cd_st = CD_UP;
                s_cd_off = 0;
            }
            if (s_aud_st == AUD_UP) s_aud_off = 0;
            s_snap_off = 0;
        }
        was_up = up;

        if (now - sec_ms >= 1000) {
            sec_ms = now;
            ride_state_get(&s_rs);
            unsigned e = atomic_load(&s_err_lines);
            dl_auto_in_t in = {
                .now = now,
                .err_win = dl_errwin_push(&ew, e - err_prev),
                .heap_min = (uint32_t)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                .phone = s_rs.phone_connected,
                .moving = moving_now(now),
                .nav_stale = s_rs.phone_connected && s_rs.nav_active && now - s_rs.phone_msg_ms > NAV_STALE_MS,
            };
            err_prev = e;
            const char *why = dl_auto_step(&au, &acfg, &in);
            if (why) take_snap(do_mark(why), why);
            validity_tick(now);
            const char *busy = busy_now(now);
            dl_otax_tick(now, busy, ble_phone_mtu() > 0);
            if (s_reboot_req && !busy) {
                ESP_LOGW(TAG, "reboot 命令：安静时刻，重启");
                dl_before_restart(NULL, 0);
                dl_ui_updating();
                vTaskDelay(pdMS_TO_TICKS(300));
                esp_restart();
            }
            if (now - met_ms >= METRIC_MS) {
                met_ms = now;
                metric(now);
            }
            static uint32_t drop_told, big_told;
            unsigned d = atomic_load(&s_line_drop);
            if (d != drop_told || s_skip_big != big_told) {
                ESP_LOGW(TAG, "日志行缓冲不够丢了 %u 行；事件/指标太长跳过 %lu 条", d - drop_told,
                         (unsigned long)(s_skip_big - big_told));
                drop_told = d;
                big_told = s_skip_big;
            }
        }
        if (up) pump(now);
        vTaskDelay(pdMS_TO_TICKS(LOOP_MS));
    }
}

void devlink_start(void)
{
    static bool started;
    if (started) return;
    started = true;
    devlink_quick_boot();   // app_init 之前把标记读进内存，任务里随后清 NVS
    uint32_t log_sz = CONFIG_DEVLINK_LOG_RING_KB * 1024u;
    uint8_t *lb = heap_caps_malloc(log_sz, MALLOC_CAP_SPIRAM);
    uint8_t *eb = heap_caps_malloc(EV_RING, MALLOC_CAP_SPIRAM);
    uint8_t *mb = heap_caps_malloc(MET_RING, MALLOC_CAP_SPIRAM);
    s_cmd_q = xQueueCreateWithCaps(CMD_Q, sizeof(cmd_item_t), MALLOC_CAP_SPIRAM);
    if (!lb || !eb || !mb || !s_cmd_q) {
        ESP_LOGE(TAG, "PSRAM 不够，devlink 不启动");
        return;
    }
    dl_ring_init(&s_log, lb, log_sz);
    dl_ring_init(&s_ev, eb, EV_RING);
    dl_ring_init(&s_met, mb, MET_RING);
    dl_logq_init(&s_logq, &s_log);
    s_ev_cur = dl_ring_oldest(&s_ev);
    s_met_cur = dl_ring_oldest(&s_met);
    atomic_store(&s_on, true);
    // 先存 prev 再发布钩子：esp_log_set_vprintf 只能先换再拿到旧值，中间别的核会进钩子读到空的 prev。
    // 所以直接对 esp_log 的函数指针做比较交换（esp_log_set_vprintf 自己也是对它原子交换），交换失败说明有人刚改过，按新值重来
    extern vprintf_like_t esp_log_vprint_func;
    vprintf_like_t cur = __atomic_load_n(&esp_log_vprint_func, __ATOMIC_ACQUIRE);
    do {
        atomic_store_explicit(&s_prev_vprintf, cur, memory_order_release);
    } while (!__atomic_compare_exchange_n(&esp_log_vprint_func, &cur, log_hook, false, __ATOMIC_SEQ_CST, __ATOMIC_ACQUIRE));
    dl_otax_init();
    dl_ui_init();
    if (xTaskCreatePinnedToCore(devlink_task, "devlink", TASK_STACK, NULL, TASK_PRIO, NULL, 0) != pdPASS)
        ESP_LOGE(TAG, "任务建不起来");
    ESP_LOGI(TAG, "启动：日志环 %lu KB（PSRAM）", (unsigned long)(log_sz / 1024));
}
