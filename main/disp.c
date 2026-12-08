#include "disp.h"
#include <stdatomic.h>
#include <string.h>
#include "bsp/esp-bsp.h"
#include "bsp/touch.h"
#include "bsp/display.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_touch.h"
#include "esp_heap_caps.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_pm.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "rot.h"
#include "perf.h"

#define W          BSP_LCD_H_RES   // 466，正方形画布
#define X_GAP      6               // CO5300 显存比屏宽，左边空 6 列（和板级包 esp_lcd_panel_set_gap 一样）
#define CHUNK_ROWS 16              // 每段 16 行 ≈ 15KB，放内部 RAM，两块轮流
#define TE_GPIO    13              // CO5300 的 TE 脚（2026-12 实测：约 60 Hz、高电平 3% 的方波）
#define BIT_FRAME  (1u << 0)
#define BIT_ANGLE  (1u << 1)
#define BIT_PANEL  (1u << 2)   // 亮度或开关屏变了
#define DIM_PCT    20          // 熄屏前先暗下来的亮度（S4）
#define SLPIN_AFTER_US  (5 * 60 * 1000000LL)   // 熄屏超过 5 分钟让面板进睡眠（SLPIN），省升压和振荡器
#define SLP_SETTLE_US   (120 * 1000LL)         // SLPIN / SLPOUT 之后要等的时间（CO5300 驱动 CO5300_SLEEP_SETTLE_TIME_MS）
#define FRESH_WAIT_US   (300 * 1000LL)         // 亮屏后等新画面最多这么久，等不到就先补送旧图
#define HELP_ROWS  1           // 核 1 帮忙算旋转时一组几行（越小，最后收回重算的浪费越少）

static const char *TAG = "disp";

static spi_device_handle_t s_spi;
static esp_lcd_touch_handle_t s_tp;
static lv_display_t *s_disp;
static SemaphoreHandle_t s_lvgl_mux, s_te, s_buf_free;
static TaskHandle_t s_push_task;
static uint16_t *s_dma[2];
static spi_transaction_ext_t s_tr[2];
static atomic_int s_deg;
static atomic_int s_bright = 80;
static atomic_bool s_on = true;
static atomic_bool s_dim;
static SemaphoreHandle_t s_lvgl_wake;   // 亮屏时叫醒 LVGL 任务（不能用任务通知：LVGL 等绘制线程用的就是它）
#if CONFIG_PM_ENABLE
static esp_pm_lock_handle_t s_pm_push, s_pm_lvgl;   // 送屏、LVGL 干活时锁 240 MHz（S3）
#endif

// 两块整帧缓冲的交接（推送任务和 LVGL 任务之间，s_buf_lock 保护）：
// s_pending = LVGL 最近画好的一帧，s_reading = 推送任务正在读的那块。LVGL 要往某块里写之前，等它不再被读。
// s_dirty = 上次推送以后 LVGL 改过的范围（画面坐标，几帧合在一起）。推送只送这些行
static portMUX_TYPE s_buf_lock = portMUX_INITIALIZER_UNLOCKED;
static const uint16_t *s_pending, *s_reading;
static const uint16_t *s_snap;    // disp_snap 正在读的那块（和 s_reading 一样，LVGL 要写它得等）
static lv_area_t s_dirty = {0, 0, W - 1, W - 1};
static bool s_dirty_any = true;
static lv_area_t s_frame_dirty;   // LVGL 任务自己用：这一帧到目前为止改过的范围
static bool s_frame_any;
// 熄屏时 LVGL 不画（S1）。亮屏时整屏重画，画好的第一帧标 s_fresh，推送任务等到它才开显示，不先露出熄屏前的旧图
static bool s_need_full;          // LVGL 任务自己用
static bool s_fresh;              // s_buf_lock 保护

// 卡顿统计（devlink 的 METRIC 每 5 秒取走一次清零）：LVGL 任务一圈（等 disp_lock + lv_timer_handler）最长、送屏一帧最长，微秒
static atomic_uint s_lv_max_us, s_push_max_us;

static void stat_max(atomic_uint *m, int64_t us)
{
    unsigned v = us > UINT32_MAX ? UINT32_MAX : (unsigned)us;
    unsigned cur = atomic_load(m);
    while (v > cur && !atomic_compare_exchange_weak(m, &cur, v)) {
    }
}

// ---- TE：屏幕每扫完一遍（约 16.7 ms）在消隐期拉高一次 ----
static volatile int64_t s_te_us, s_te_period;

static void IRAM_ATTR te_isr(void *arg)
{
    int64_t now = esp_timer_get_time();
    if (s_te_us) s_te_period = now - s_te_us;
    s_te_us = now;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_te, &woken);
    if (woken) portYIELD_FROM_ISR();
}

// 等下一次消隐开始再写显存，从第 y1 行写起。row_us16 = 写一行要多少微秒 ×16（上次推送量的）。
// 写得比扫描快：消隐一开始就写，写的行一直在扫描前面，这一遍扫出来就是整张新图。
// 写得比扫描慢（转了角度要逐点算）：等扫描走过第 y1 行再写，这一遍扫到的全是旧图，下一遍追不上写的行，全是新图。
// 两种都不会在一遍扫描里出现新旧分界线。40 ms 没等到（关屏时没有 TE）就直接写
static void wait_te(int y1, int64_t row_us16)
{
    xSemaphoreTake(s_te, 0);
    if (xSemaphoreTake(s_te, pdMS_TO_TICKS(40)) != pdTRUE) return;
    int64_t period = s_te_period;
    if (period <= 0 || row_us16 * W <= period * 16) return;
    int64_t until = s_te_us + 800 + period * y1 / W;
    int64_t left = until - esp_timer_get_time();
    if (left > 2000) vTaskDelay(pdMS_TO_TICKS(left / 1000 - 1));
    while (esp_timer_get_time() < until) {
    }
}

// ---- QSPI 命令（和 CO5300 驱动同样的编码：单线 0x02 + 24 位地址 [00 reg 00] + 参数）----
static void cmd(uint8_t reg, const uint8_t *p, int n)
{
    spi_transaction_t t = {
        .cmd = 0x02,
        .addr = (uint32_t)reg << 8,
        .length = n * 8,
        .tx_buffer = n ? p : NULL,
    };
    spi_device_polling_transmit(s_spi, &t);
}

static void set_brightness(int pct)
{
    uint8_t v = (uint8_t)(pct * 255 / 100);
    cmd(0x51, &v, 1);
}

// 设定亮度；熄屏前的暗屏阶段不超过 DIM_PCT
static int shown_brightness(void)
{
    int b = atomic_load(&s_bright);
    return atomic_load(&s_dim) && b > DIM_PCT ? DIM_PCT : b;
}

// ---- 核 1 帮推送任务算旋转（I6）----
// 任意角度每段 16 行要逐点双线性，推送任务一个核算不完。每段拆成 1 行一组，推送任务和核 1 上最低优先级的
// 辅助任务从同一个计数器领组。辅助任务只在核 1 没别的事（LVGL 在等推送、两个绘制线程空着）时才跑，
// 算进自己的一行小缓冲，交的时候在锁里拷进发送缓冲。推送任务领完以后，辅助任务手上还没交的组直接收回来自己算
// （辅助任务可能正被 LVGL 抢走），所以推送任务从不等辅助任务；辅助任务晚交的结果对不上号就扔掉。
static portMUX_TYPE s_help_lock = portMUX_INITIALIZER_UNLOCKED;
static TaskHandle_t s_help;
static struct {
    const uint16_t *fb;
    rot_t r;
    uint16_t *dst;
    int y0, groups, next;
    uint32_t job;                 // 每段加一
    bool open;
    uint8_t st[CHUNK_ROWS / HELP_ROWS];   // 0 没人领、1 辅助任务在算、2 辅助任务交了、3 推送任务自己算
} s_hj;
static uint16_t s_help_row[W * HELP_ROWS];
static uint32_t s_help_done, s_help_all;   // 统计：辅助任务交上来的行数、任意角度总行数（推送日志里打占比）

static void help_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        for (;;) {
            portENTER_CRITICAL(&s_help_lock);
            if (!s_hj.open || s_hj.next >= s_hj.groups) {
                portEXIT_CRITICAL(&s_help_lock);
                break;
            }
            int g = s_hj.next++;
            s_hj.st[g] = 1;
            uint32_t job = s_hj.job;
            const uint16_t *fb = s_hj.fb;
            rot_t r = s_hj.r;
            int y = s_hj.y0 + g * HELP_ROWS;
            portEXIT_CRITICAL(&s_help_lock);
            rot_fill(fb, W, y, HELP_ROWS, &r, s_help_row);   // fb 可能已经被 LVGL 改写：那时这段早关了，结果会被扔掉
            portENTER_CRITICAL(&s_help_lock);
            if (s_hj.open && s_hj.job == job && s_hj.st[g] == 1) {
                memcpy(s_hj.dst + g * HELP_ROWS * W, s_help_row, sizeof s_help_row);   // 1 行 932 B，几微秒
                s_hj.st[g] = 2;
                s_help_done += HELP_ROWS;
            }
            portEXIT_CRITICAL(&s_help_lock);
        }
    }
}

// 算一段（rows 行）进发送缓冲。0/90/180/270° 很快，不分
static void fill_chunk(const uint16_t *fb, const rot_t *r, int y0, int rows, uint16_t *dst)
{
    if (!s_help || !rot_is_slow(r) || rows % HELP_ROWS) {
        rot_fill(fb, W, y0, rows, r, dst);
        return;
    }
    int groups = rows / HELP_ROWS;
    portENTER_CRITICAL(&s_help_lock);
    s_help_all += rows;
    s_hj.fb = fb;
    s_hj.r = *r;
    s_hj.dst = dst;
    s_hj.y0 = y0;
    s_hj.groups = groups;
    s_hj.next = 0;
    s_hj.job++;
    memset(s_hj.st, 0, sizeof s_hj.st);
    s_hj.open = true;
    portEXIT_CRITICAL(&s_help_lock);
    xTaskNotifyGive(s_help);
    for (;;) {
        portENTER_CRITICAL(&s_help_lock);
        int g = s_hj.next < groups ? s_hj.next++ : -1;
        if (g >= 0) s_hj.st[g] = 3;
        portEXIT_CRITICAL(&s_help_lock);
        if (g < 0) break;
        rot_fill(fb, W, y0 + g * HELP_ROWS, HELP_ROWS, r, dst + g * HELP_ROWS * W);
    }
    // 辅助任务还没交的：收回来自己算
    for (int g = 0; g < groups; g++) {
        portENTER_CRITICAL(&s_help_lock);
        bool take = s_hj.st[g] == 1;
        if (take) s_hj.st[g] = 3;
        portEXIT_CRITICAL(&s_help_lock);
        if (take) rot_fill(fb, W, y0 + g * HELP_ROWS, HELP_ROWS, r, dst + g * HELP_ROWS * W);
    }
    portENTER_CRITICAL(&s_help_lock);
    s_hj.open = false;
    portEXIT_CRITICAL(&s_help_lock);
}

// 送屏幕第 y1..y2 行（整行宽）：设好窗口，0x2C 开始写，之后各段不带命令、片选一直拉低，数据连成一串。
// 两块小缓冲轮流：第 k 段算好就排队发送，接着算 k+1；复用缓冲前等第 k-2 段发完。
static void push_rows(const uint16_t *fb, const rot_t *r, int y1, int y2)
{
    spi_device_acquire_bus(s_spi, portMAX_DELAY);
    uint8_t ca[4] = {0, X_GAP, (W - 1 + X_GAP) >> 8, (W - 1 + X_GAP) & 0xFF};
    uint8_t ra[4] = {y1 >> 8, y1 & 0xFF, y2 >> 8, y2 & 0xFF};
    cmd(0x2A, ca, 4);
    cmd(0x2B, ra, 4);
    int k = 0, inflight = 0;
    for (int y = y1; y <= y2; y += CHUNK_ROWS, k++) {
        int rows = y2 + 1 - y < CHUNK_ROWS ? y2 + 1 - y : CHUNK_ROWS;
        if (inflight == 2) {
            spi_transaction_t *done;
            spi_device_get_trans_result(s_spi, &done, portMAX_DELAY);
            inflight--;
        }
        uint16_t *buf = s_dma[k & 1];
        fill_chunk(fb, r, y, rows, buf);
        spi_transaction_ext_t *t = &s_tr[k & 1];
        memset(t, 0, sizeof *t);
        t->base.flags = SPI_TRANS_MODE_QIO;
        if (y + rows <= y2) t->base.flags |= SPI_TRANS_CS_KEEP_ACTIVE;
        if (k == 0) {
            t->base.cmd = 0x32;
            t->base.addr = 0x2C << 8;
        } else {
            t->base.flags |= SPI_TRANS_VARIABLE_CMD | SPI_TRANS_VARIABLE_ADDR;   // 后续段：没有命令和地址
        }
        t->base.length = W * rows * 16;
        t->base.tx_buffer = buf;
        spi_device_queue_trans(s_spi, &t->base, portMAX_DELAY);
        inflight++;
    }
    while (inflight--) {
        spi_transaction_t *done;
        spi_device_get_trans_result(s_spi, &done, portMAX_DELAY);
    }
    spi_device_release_bus(s_spi);
}

// 画面上改过的范围 → 屏幕上要重送的行。转 0/90/180/270° 时行号可以直接换算；其他角度把改过的矩形
// 扩 1 像素（双线性取邻点）、四个角转到屏幕上取行范围，再上下各多 1 行（rot_rows，主机测试 test_rot.c）。
// 行起点取偶数、终点取奇数（CO5300 的窗口要求）
static void dirty_rows(const lv_area_t *a, const rot_t *r, int *y1, int *y2)
{
    int lo, hi;
    switch (r->deg) {
    case 0: lo = a->y1; hi = a->y2; break;
    case 90: lo = a->x1; hi = a->x2; break;                    // 屏幕 (px, py) 显示画面 (py, W-1-px)
    case 180: lo = W - 1 - a->y2; hi = W - 1 - a->y1; break;
    case 270: lo = W - 1 - a->x2; hi = W - 1 - a->x1; break;   // 屏幕 (px, py) 显示画面 (W-1-py, px)
    default: rot_rows(r, W, a->x1, a->y1, a->x2, a->y2, &lo, &hi); break;
    }
    // 斜着转时画面四角会落到屏幕外：范围整个在外面也至少送 2 行（看不见，免得窗口为空）
    if (lo > W - 2) lo = W - 2;
    if (hi < 1) hi = 1;
    lo = lo < 0 ? 0 : lo & ~1;
    hi = hi > W - 1 ? W - 1 : hi | 1;
    *y1 = lo;
    *y2 = hi > W - 1 ? W - 1 : hi;
}

static TickType_t ticks_until(int64_t t_us)
{
    int64_t left = t_us - esp_timer_get_time();
    return left <= 0 ? 0 : pdMS_TO_TICKS(left / 1000 + 1);
}

// 屏幕开关（S1、S4）：
//   关：亮度 0 → 0x28 关显示。之后 5 分钟还没开，再发 0x10（SLPIN）让面板睡下。
//   开：睡下过的先 0x11（SLPOUT），等够 120 ms 才写显存；然后等 LVGL 整屏重画的第一帧（最多 300 ms），
//       整屏送完再 0x29 开显示、恢复亮度。这样亮屏不先闪一下熄屏前的旧图。
static void push_task(void *arg)
{
    rot_t r;
    rot_set(&r, 0);
    bool panel_on = true, have = false;
    bool awaiting = false, slept = false;   // 开了屏在等新画面；面板睡下了（SLPIN）
    int64_t off_us = 0, on_us = 0, slp_us = 0;   // 关屏时刻、开屏时刻、上次 SLPIN/SLPOUT 时刻
    uint32_t n = 0;
    int64_t busy_us = 0, row_us16 = 0, last_log = esp_timer_get_time();
    for (;;) {
        uint32_t bits = 0;
        TickType_t wait = portMAX_DELAY;
        if (awaiting) wait = ticks_until(on_us + FRESH_WAIT_US);
        else if (!panel_on && !slept) wait = ticks_until(off_us + SLPIN_AFTER_US);
        xTaskNotifyWait(0, UINT32_MAX, &bits, wait);
        if (bits & BIT_FRAME) have = true;
        int deg = atomic_load(&s_deg);
        bool redraw = deg != r.deg;
        if (redraw) rot_set(&r, deg);
        if (bits & BIT_PANEL) {
            bool on = atomic_load(&s_on);
            if (on != panel_on) {
                if (on) {
                    awaiting = true;   // 关屏期间没画、没送，屏里是旧图：等新画面
                    on_us = esp_timer_get_time();
                    if (slept) {
                        int64_t t = slp_us + SLP_SETTLE_US;   // SLPIN 之后也要隔 120 ms 才能 SLPOUT
                        while (esp_timer_get_time() < t) vTaskDelay(ticks_until(t) ? ticks_until(t) : 1);
                        cmd(0x11, NULL, 0);
                        slp_us = esp_timer_get_time();
                        slept = false;
                    }
                } else {
                    set_brightness(0);
                    cmd(0x28, NULL, 0);
                    off_us = esp_timer_get_time();
                    awaiting = false;
                    portENTER_CRITICAL(&s_buf_lock);
                    s_fresh = false;
                    portEXIT_CRITICAL(&s_buf_lock);
                }
                panel_on = on;
            }
            if (on && !awaiting) set_brightness(shown_brightness());
        }
        if (!panel_on && !slept && esp_timer_get_time() - off_us >= SLPIN_AFTER_US) {
            cmd(0x10, NULL, 0);
            slp_us = esp_timer_get_time();
            slept = true;
            ESP_LOGI(TAG, "panel sleep (SLPIN), off %lld s", (esp_timer_get_time() - off_us) / 1000000);
        }

        bool repush = false;
        if (awaiting) {
            portENTER_CRITICAL(&s_buf_lock);
            bool fresh = s_fresh;
            s_fresh = false;
            portEXIT_CRITICAL(&s_buf_lock);
            bool late = esp_timer_get_time() - on_us >= FRESH_WAIT_US;
            if (!fresh && !late) continue;
            int64_t t = slp_us + SLP_SETTLE_US;   // 刚 SLPOUT：等够 120 ms 再写显存（多数时候 LVGL 画整屏已经用掉这段时间）
            while (esp_timer_get_time() < t) vTaskDelay(ticks_until(t) ? ticks_until(t) : 1);
            ESP_LOGI(TAG, "screen on after %lld ms%s", (esp_timer_get_time() - on_us) / 1000, fresh ? "" : " (no fresh frame, old image)");
            awaiting = false;
            repush = true;
        }
        if (have && panel_on && ((bits & BIT_FRAME) || redraw || repush)) {
            // 总是推最新那一帧，推的时候标记它在被读，LVGL 不会往里写。
            // 只有新画面时送改过的行；转了角度、补开屏时整屏送
            portENTER_CRITICAL(&s_buf_lock);
            const uint16_t *fb = s_reading = s_pending;
            lv_area_t a = s_dirty;
            bool any = s_dirty_any;
            s_dirty_any = false;
            portEXIT_CRITICAL(&s_buf_lock);
            int y1 = 0, y2 = W - 1;
            if (!redraw && !repush && any) dirty_rows(&a, &r, &y1, &y2);
            if (redraw) row_us16 = 0;   // 换了角度，每行要多久重新量
            wait_te(y1, row_us16);
#if CONFIG_PM_ENABLE
            esp_pm_lock_acquire(s_pm_push);   // 送屏期间不降频：算一段、等 DMA、再算下一段，中间不来回切 80/240
#endif
            int64_t t0 = esp_timer_get_time();
            push_rows(fb, &r, y1, y2);
            int64_t last_push = esp_timer_get_time() - t0;
            stat_max(&s_push_max_us, last_push);
#if CONFIG_PM_ENABLE
            esp_pm_lock_release(s_pm_push);
#endif
            row_us16 = last_push * 16 / (y2 - y1 + 1);
            portENTER_CRITICAL(&s_buf_lock);
            s_reading = NULL;
            portEXIT_CRITICAL(&s_buf_lock);
            xSemaphoreGive(s_buf_free);
            busy_us += last_push;
            n++;
#if CONFIG_S3GATE_PERF
            if (bits & BIT_FRAME) perf_push(last_push);
#endif
        }
        if (repush) {
            cmd(0x29, NULL, 0);
            set_brightness(shown_brightness());
        }

        int64_t now = esp_timer_get_time();
        if (now - last_log > 3000000 && n) {
            portENTER_CRITICAL(&s_help_lock);
            uint32_t hd = s_help_done, ha = s_help_all;
            s_help_done = s_help_all = 0;
            portEXIT_CRITICAL(&s_help_lock);
            // rot2 = 任意角度时核 1 帮算的行占比（0/90/180/270° 时不分，打 -1）
            ESP_LOGI(TAG, "push %lu frames, avg %lld ms, deg %d, te %lld us, rot2 %ld%%", (unsigned long)n, busy_us / n / 1000,
                     r.deg, s_te_period, ha ? (long)(hd * 100 / ha) : -1L);
            n = 0;
            busy_us = 0;
            last_log = now;
        }
    }
}

#if CONFIG_S3GATE_PERF
// 一帧的绘制时间 = 开始刷新到最后一块交出去，减掉中间等推送腾缓冲的时间
static int64_t s_refr_t0, s_wait_t0, s_wait_sum;
static int s_px;
static int64_t s_sync;
int perf_disp_deg(void) { return atomic_load(&s_deg); }

static void perf_ev(lv_event_t *e)
{
    int64_t now = esp_timer_get_time();
    switch (lv_event_get_code(e)) {
    case LV_EVENT_REFR_START: s_refr_t0 = now; s_wait_sum = 0; break;
    case LV_EVENT_FLUSH_WAIT_START: s_wait_t0 = now; break;
    case LV_EVENT_RENDER_START: s_sync = now - s_refr_t0 - s_wait_sum; break;
    case LV_EVENT_FLUSH_WAIT_FINISH: s_wait_sum += now - s_wait_t0; break;
    default: break;
    }
}
#endif

// a 扩大到也包住 b
static void join(lv_area_t *a, const lv_area_t *b)
{
    if (b->x1 < a->x1) a->x1 = b->x1;
    if (b->y1 < a->y1) a->y1 = b->y1;
    if (b->x2 > a->x2) a->x2 = b->x2;
    if (b->y2 > a->y2) a->y2 = b->y2;
}

// DIRECT 模式、两块整帧缓冲：LVGL 只重画变了的区域，但每块缓冲始终是完整画面。
// 一帧的最后一块区域到了才交给推送任务。交出去不算 flush 完成（不调 lv_display_flush_ready），
// LVGL 下次要写某块缓冲之前会调 flush_wait_cb，在那里等推送任务读完这块。
// 于是 LVGL 画下一帧（写另一块）和推送任务送这一帧同时进行，不用互相等。
static void flush_cb(lv_display_t *d, const lv_area_t *area, uint8_t *px)
{
#if CONFIG_S3GATE_PERF
    s_px += lv_area_get_size(area);
#endif
    if (s_frame_any) join(&s_frame_dirty, area);
    else s_frame_dirty = *area;
    s_frame_any = true;
    if (!lv_display_flush_is_last(d)) {
        lv_display_flush_ready(d);
        return;
    }
#if CONFIG_S3GATE_PERF
    perf_draw(esp_timer_get_time() - s_refr_t0 - s_wait_sum, s_wait_sum, s_px, s_sync);
    s_px = 0;
#endif
    portENTER_CRITICAL(&s_buf_lock);
    s_pending = (const uint16_t *)lv_display_get_buf_active(d)->data;
    if (s_dirty_any) join(&s_dirty, &s_frame_dirty);
    else s_dirty = s_frame_dirty;
    s_dirty_any = true;
    if (s_need_full) s_fresh = true;   // 亮屏后整屏重画的第一帧
    portEXIT_CRITICAL(&s_buf_lock);
    s_need_full = false;
    s_frame_any = false;
    xTaskNotify(s_push_task, BIT_FRAME, eSetBits);
}

// LVGL 将要往当前缓冲里写（同步上一帧改过的区域、画新一帧）：等推送任务不在读它
static void flush_wait_cb(lv_display_t *d)
{
    const void *want = lv_display_get_buf_active(d)->data;
    for (;;) {
        portENTER_CRITICAL(&s_buf_lock);
        bool busy = s_reading == want || s_snap == want;
        portEXIT_CRITICAL(&s_buf_lock);
        if (!busy) return;
        xSemaphoreTake(s_buf_free, pdMS_TO_TICKS(50));
    }
}

static void touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
#if CONFIG_S3GATE_PERF
    int fx, fy;
    bool fp;
    if (perf_touch(&fx, &fy, &fp)) {
        data->point.x = fx;
        data->point.y = fy;
        data->state = fp ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
        return;
    }
#endif
    esp_lcd_touch_point_data_t p;
    uint8_t cnt = 0;
    esp_lcd_touch_read_data(s_tp);
    if (esp_lcd_touch_get_data(s_tp, &p, &cnt, 1) == ESP_OK && cnt > 0) {
        rot_t r;
        rot_set(&r, atomic_load(&s_deg));
        int x, y;
        rot_point(&r, W, p.x, p.y, &x, &y);
        data->point.x = x < 0 ? 0 : (x >= W ? W - 1 : x);
        data->point.y = y < 0 ? 0 : (y >= W ? W - 1 : y);
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

static uint32_t tick_cb(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

// 熄屏时不画（S1）：关掉 LVGL 的重画登记，刷新定时器就不再被唤醒，地图取样、秒针、动画都不画进帧缓冲。
// 定时器照跑（app.c 每 100 ms 的 tick 要看车速、来电、按键来亮屏，触摸也要读），只是不出画面。
// 亮屏时打开登记、整屏标脏，下一帧整屏重画
static void set_drawing(bool on)
{
    if (on) {
        lv_display_enable_invalidation(s_disp, true);
        lv_obj_invalidate(lv_display_get_screen_active(s_disp));   // 整个屏幕范围；各层（顶层、系统层）在这范围里一起重画
        s_need_full = true;
    } else {
        lv_display_enable_invalidation(s_disp, false);   // 已登记没画的还会画一次，推送任务看到关屏不送
    }
}

// 画屏任务登记到任务看门狗：一圈最多 50 ms，5 秒没喂（卡在锁上或某一帧里）就整机重启。
// 不重启的话屏幕会定在最后一帧，「数据中断」提示也是这个任务画的，同样出不来。
static void lvgl_task(void *arg)
{
    bool drawing = true;
    ESP_ERROR_CHECK(esp_task_wdt_add(NULL));
    for (;;) {
        esp_task_wdt_reset();
        uint32_t ms = 5;
        int64_t t0 = esp_timer_get_time();
        if (disp_lock(-1)) {
            bool on = atomic_load(&s_on);
            if (on != drawing) {
                set_drawing(on);
                drawing = on;
            }
#if CONFIG_PM_ENABLE
            esp_pm_lock_acquire(s_pm_lvgl);   // 画一帧中途等绘制线程时两个核可能都空着，别在这时降到 80 MHz
#endif
            ms = lv_timer_handler();
#if CONFIG_PM_ENABLE
            esp_pm_lock_release(s_pm_lvgl);
#endif
            disp_unlock();
        }
        stat_max(&s_lv_max_us, esp_timer_get_time() - t0);
        if (ms < 5) ms = 5;
        if (ms > 50) ms = 50;
        xSemaphoreTake(s_lvgl_wake, pdMS_TO_TICKS(ms));   // 亮屏时 disp_set_power 叫醒，不用等满
    }
}

// 板级包按官方的 40 MHz 建好总线、复位并初始化屏幕；之后换成自己的 SPI 设备（更快的时钟、整帧连续发）
static esp_err_t panel_init(void)
{
    esp_lcd_panel_handle_t panel;
    esp_lcd_panel_io_handle_t io;
    bsp_display_config_t pcfg = {.max_transfer_sz = W * CHUNK_ROWS * 2};
    ESP_RETURN_ON_ERROR(bsp_display_new(&pcfg, &panel, &io), TAG, "panel");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_del(io), TAG, "io del");   // 板级包的 panel 对象之后不再用

    spi_device_interface_config_t dc = {
        .command_bits = 8,
        .address_bits = 24,
        .mode = 0,
        .clock_speed_hz = CONFIG_S3GATE_QSPI_MHZ * 1000 * 1000,
        .spics_io_num = BSP_LCD_CS,
        .flags = SPI_DEVICE_HALFDUPLEX,
        .queue_size = 2,
    };
    ESP_RETURN_ON_ERROR(spi_bus_add_device(BSP_LCD_SPI_NUM, &dc, &s_spi), TAG, "spi dev");
    int khz = 0;
    spi_device_get_actual_freq(s_spi, &khz);
    ESP_LOGI(TAG, "qspi %d kHz", khz);
    set_brightness(80);   // 推送任务启动前，总线只有这里用

    s_te = xSemaphoreCreateBinary();
    gpio_config_t te = {.pin_bit_mask = 1ULL << TE_GPIO, .mode = GPIO_MODE_INPUT, .intr_type = GPIO_INTR_POSEDGE};
    ESP_RETURN_ON_ERROR(gpio_config(&te), TAG, "te gpio");
    esp_err_t err = gpio_install_isr_service(0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    return gpio_isr_handler_add(TE_GPIO, te_isr, NULL);
}

esp_err_t disp_init(void)
{
    ESP_RETURN_ON_ERROR(panel_init(), TAG, "panel");

    bsp_display_cfg_t tcfg = {.touch_flags = {.mirror_x = 1, .mirror_y = 1}};
    ESP_RETURN_ON_ERROR(bsp_touch_new(&tcfg, &s_tp), TAG, "touch");

    s_lvgl_mux = xSemaphoreCreateRecursiveMutex();
    s_buf_free = xSemaphoreCreateBinary();
    s_lvgl_wake = xSemaphoreCreateBinary();
    for (int i = 0; i < 2; i++) {
        s_dma[i] = heap_caps_aligned_alloc(4, W * CHUNK_ROWS * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        ESP_RETURN_ON_FALSE(s_dma[i], ESP_ERR_NO_MEM, TAG, "dma buf");
    }

    lv_init();
    lv_tick_set_cb(tick_cb);
    size_t fb_size = W * W * 2;
    void *fb0 = heap_caps_aligned_alloc(64, fb_size, MALLOC_CAP_SPIRAM);
    void *fb1 = heap_caps_aligned_alloc(64, fb_size, MALLOC_CAP_SPIRAM);
    ESP_RETURN_ON_FALSE(fb0 && fb1, ESP_ERR_NO_MEM, TAG, "frame buf");
    s_disp = lv_display_create(W, W);
    lv_display_set_color_format(s_disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(s_disp, fb0, fb1, fb_size, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(s_disp, flush_cb);
    lv_display_set_flush_wait_cb(s_disp, flush_wait_cb);
#if CONFIG_S3GATE_PERF
    lv_display_add_event_cb(s_disp, perf_ev, LV_EVENT_ALL, NULL);
#endif

    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, touch_read_cb);

#if CONFIG_PM_ENABLE
    ESP_RETURN_ON_ERROR(esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "push", &s_pm_push), TAG, "pm lock");
    ESP_RETURN_ON_ERROR(esp_pm_lock_create(ESP_PM_CPU_FREQ_MAX, 0, "lvgl", &s_pm_lvgl), TAG, "pm lock");
#endif
    // 核 1 最低优先级（1）：只吃核 1 的空闲时间，LVGL、绘制线程（3）、其他任务一来就让
    if (xTaskCreatePinnedToCore(help_task, "rot2", 2560, NULL, 1, &s_help, 1) != pdPASS) {
        s_help = NULL;
        ESP_LOGW(TAG, "rot2 task failed, rotation on one core");
    }
    xTaskCreatePinnedToCore(push_task, "push", 4096, NULL, 6, &s_push_task, 0);
    xTaskCreatePinnedToCore(lvgl_task, "lvgl", 8192, NULL, 5, NULL, 1);
#if CONFIG_S3GATE_PERF
    perf_start();
#endif
    return ESP_OK;
}

bool disp_lock(int timeout_ms)
{
    TickType_t t = timeout_ms < 0 ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    return xSemaphoreTakeRecursive(s_lvgl_mux, t) == pdTRUE;
}

void disp_unlock(void)
{
    xSemaphoreGiveRecursive(s_lvgl_mux);
}

void disp_set_rotation(int deg)
{
    atomic_store(&s_deg, ((deg % 360) + 360) % 360); // 和 rot_t.deg 同一取值范围，才能比较是否变了
    if (s_push_task) xTaskNotify(s_push_task, BIT_ANGLE, eSetBits);
}

void disp_set_brightness(int pct)
{
    atomic_store(&s_bright, pct < 5 ? 5 : pct > 100 ? 100 : pct);   // 最低 5%，免得以为关屏了
    if (s_push_task) xTaskNotify(s_push_task, BIT_PANEL, eSetBits);
}

void disp_set_power(bool on)
{
    if (atomic_exchange(&s_on, on) != on) ESP_LOGI(TAG, "screen %s", on ? "on" : "off");
    if (on) atomic_store(&s_dim, false);
    if (s_push_task) xTaskNotify(s_push_task, BIT_PANEL, eSetBits);
    if (s_lvgl_wake) xSemaphoreGive(s_lvgl_wake);
}

void disp_set_dim(bool dim)
{
    if (atomic_exchange(&s_dim, dim) == dim) return;
    if (s_push_task) xTaskNotify(s_push_task, BIT_PANEL, eSetBits);
}

bool disp_is_on(void) { return atomic_load(&s_on); }

void disp_take_frame_max(int *lv_ms, int *push_ms)
{
    *lv_ms = (int)((atomic_exchange(&s_lv_max_us, 0) + 999) / 1000);
    *push_ms = (int)((atomic_exchange(&s_push_max_us, 0) + 999) / 1000);
}

// 读的是最近交给推送任务的那块（屏上正显示或马上要显示的画面），不拿 disp_lock、不等 LVGL：
// 画屏任务卡死时 s_pending 停在最后一帧，照样能读。读的时候标 s_snap，LVGL 要往这块写会在 flush_wait_cb 里等
bool disp_snap(void (*fn)(const uint16_t *fb, int w, void *ctx), void *ctx)
{
    if (!s_buf_free) return false;
    portENTER_CRITICAL(&s_buf_lock);
    const uint16_t *fb = s_snap = s_pending;
    portEXIT_CRITICAL(&s_buf_lock);
    if (fb) fn(fb, W, ctx);
    portENTER_CRITICAL(&s_buf_lock);
    s_snap = NULL;
    portEXIT_CRITICAL(&s_buf_lock);
    xSemaphoreGive(s_buf_free);
    return fb != NULL;
}
