#include "sys.h"
#include "disp.h"
#include "autobri.h"
#include "ride_state.h"
#include "onboard.h"
#include "bsp/esp-bsp.h"
#include "driver/i2c_master.h"
#include "esp_codec_dev.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include <math.h>
#include <stdatomic.h>
#include <string.h>
#include <sys/time.h>

static const char *TAG = "sys";

// ---- AXP2101 寄存器（XPowersLib src/REG/AXP2101Constants.h，数据手册 v1.4） ----
#define AXP_ADDR        0x34
#define AXP_STATUS1     0x00   // bit5 VBUS 有效，bit3 电池接着
#define AXP_STATUS2     0x01   // bit6:5 01 充电 / 10 放电 / 00 待机；bit2:0 充电器状态，4 = 充满
#define AXP_COMMON      0x10   // bit0 写 1 断电
#define AXP_GAUGE_CTRL  0x18   // bit3 电量计
#define AXP_PWRON_SRC   0x20   // 这次是怎么上电的：bit0 电源键，bit1 IRQ 脚，bit2 插 USB，bit3 充电，bit4 插电池，bit5 EN 脚
#define AXP_PWROFF_SRC  0x21   // 上次是怎么断电的：bit0 按住电源键，bit1 软件关机，bit3 电压过低……
#define AXP_KEY_LEVEL   0x27   // bit5:4 长按判定时间，bit3:2 按住断电时间，bit1:0 按住开机时间（128 ms/512 ms/1 s/2 s）
#define AXP_ADC_CTRL    0x30   // bit0 电池电压测量
#define AXP_VBAT_H      0x34   // 电池电压 14 位，mV（高 6 位在 0x34 低位）
#define AXP_INTEN2      0x41   // bit3 短按、bit2 长按 中断使能
#define AXP_INTSTS1     0x48   // 三个中断状态寄存器，写 1 清零
#define AXP_INTSTS2     0x49
#define AXP_BAT_DET     0x68   // bit0 电池检测
#define AXP_BAT_PCT     0xA4

// ---- PCF85063 ----
#define RTC_ADDR        0x51
#define RTC_SEC         0x04   // 04 秒（bit7 = 掉过电，时间不可信）05 分 06 时 07 日 08 星期 09 月 0A 年，BCD

static i2c_master_dev_handle_t s_axp, s_rtc;
static atomic_int s_key = SYS_KEY_NONE;
static int s_bright = 80, s_vol = 60, s_sleep = 120, s_tz = 480;
static bool s_clock_ok;
static QueueHandle_t s_beep_q;

static int rd(i2c_master_dev_handle_t d, uint8_t reg, uint8_t *v, size_t n)
{
    return i2c_master_transmit_receive(d, &reg, 1, v, n, 50) == ESP_OK ? 0 : -1;
}

static int wr(i2c_master_dev_handle_t d, uint8_t reg, const uint8_t *v, size_t n)
{
    uint8_t b[8];
    b[0] = reg;
    memcpy(b + 1, v, n);
    return i2c_master_transmit(d, b, n + 1, 50) == ESP_OK ? 0 : -1;
}

static void axp_set(uint8_t reg, uint8_t mask, uint8_t val)
{
    uint8_t v;
    if (rd(s_axp, reg, &v, 1)) return;
    v = (v & ~mask) | (val & mask);
    wr(s_axp, reg, &v, 1);
}

// ---- 设置 ----

static void nvs_put(const char *key, int v)
{
    nvs_handle_t h;
    if (nvs_open("sys", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_i32(h, key, v);
    nvs_commit(h);
    nvs_close(h);
}

static void load_settings(void)
{
    nvs_handle_t h;
    if (nvs_open("sys", NVS_READONLY, &h) != ESP_OK) return;
    int32_t v;
    if (nvs_get_i32(h, "bright", &v) == ESP_OK) s_bright = v;
    if (nvs_get_i32(h, "vol", &v) == ESP_OK) s_vol = v;
    if (nvs_get_i32(h, "sleep", &v) == ESP_OK) s_sleep = v;
    if (nvs_get_i32(h, "tz", &v) == ESP_OK) s_tz = v;
    nvs_close(h);
}

int sys_brightness(void) { return s_bright; }
int sys_volume(void) { return s_vol; }
int sys_sleep_s(void) { return s_sleep; }

void sys_set_brightness(int pct)
{
    s_bright = pct < 5 ? 5 : pct > 100 ? 100 : pct;
    disp_set_brightness(autobri_shown(s_bright));   // 手动亮度是白天档；夜间这时还是夜间档（G2，autobri.h）
    nvs_put("bright", s_bright);
}

void sys_set_volume(int pct)
{
    s_vol = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    nvs_put("vol", s_vol);
    sys_beep();
}

void sys_set_sleep_s(int s)
{
    s_sleep = s < 0 ? 0 : s;
    nvs_put("sleep", s_sleep);
}

// ---- 时钟 ----

static uint8_t bcd(int v) { return (uint8_t)((v / 10) << 4 | v % 10); }
static int unbcd(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }

static void rtc_load(void)
{
    uint8_t r[7];
    if (!s_rtc || rd(s_rtc, RTC_SEC, r, 7)) return;
    if (r[0] & 0x80) {   // 掉过电：芯片里的时间不可信
        ESP_LOGI(TAG, "rtc not set");
        return;
    }
    struct tm t = {
        .tm_sec = unbcd(r[0] & 0x7F), .tm_min = unbcd(r[1] & 0x7F), .tm_hour = unbcd(r[2] & 0x3F),
        .tm_mday = unbcd(r[3] & 0x3F), .tm_mon = unbcd(r[5] & 0x1F) - 1, .tm_year = unbcd(r[6]) + 100,
    };
    if (t.tm_year < 126) return;   // 2026 年以前当成没对过时
    // 芯片里存的是 UTC。mktime 在没设 TZ 时按 UTC 算
    struct timeval tv = {.tv_sec = mktime(&t)};
    settimeofday(&tv, NULL);
    s_clock_ok = true;
    ESP_LOGI(TAG, "clock from rtc: %04d-%02d-%02d %02d:%02d UTC", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
             t.tm_hour, t.tm_min);
}

void sys_set_clock(int64_t unix_s, int tz_min)
{
    struct timeval tv = {.tv_sec = (time_t)unix_s};
    settimeofday(&tv, NULL);
    s_clock_ok = true;
    if (tz_min != s_tz) {
        s_tz = tz_min;
        nvs_put("tz", s_tz);
    }
    struct tm t;
    time_t now = (time_t)unix_s;
    gmtime_r(&now, &t);
    uint8_t r[7] = {bcd(t.tm_sec), bcd(t.tm_min), bcd(t.tm_hour), bcd(t.tm_mday), (uint8_t)t.tm_wday,
                    bcd(t.tm_mon + 1), bcd(t.tm_year % 100)};
    if (s_rtc) wr(s_rtc, RTC_SEC, r, 7);   // 写秒的同时清掉 bit7（掉电标志）
    ESP_LOGI(TAG, "clock set: %lld tz %d", (long long)unix_s, tz_min);
}

bool sys_clock(struct tm *out)
{
    if (!s_clock_ok) return false;
    time_t now = time(NULL) + (time_t)s_tz * 60;
    gmtime_r(&now, out);
    return true;
}

// ---- 提示音 ----

static void beep_task(void *arg)
{
    esp_codec_dev_handle_t spk = NULL;
    static int16_t pcm[16000 * 12 / 100];   // 120 ms，16 kHz 单声道
    const int n = sizeof pcm / sizeof pcm[0];
    for (int i = 0; i < n; i++) {
        float env = fminf(1.0f, fminf(i, n - i) / 160.0f);   // 前后各 10 ms 渐变，免得咔哒声
        pcm[i] = (int16_t)(sinf(2 * (float)M_PI * 1800 * i / 16000) * 12000 * env);
    }
    for (;;) {
        uint8_t dummy;
        xQueueReceive(s_beep_q, &dummy, portMAX_DELAY);
        if (s_vol <= 0) continue;
        if (!spk) {
            spk = bsp_audio_codec_speaker_init();
            if (!spk) {
                ESP_LOGE(TAG, "speaker init failed");
                continue;
            }
        }
        esp_codec_dev_sample_info_t fs = {.sample_rate = 16000, .channel = 1, .bits_per_sample = 16};
        if (esp_codec_dev_open(spk, &fs) != ESP_CODEC_DEV_OK) continue;
        esp_codec_dev_set_out_vol(spk, s_vol);
        esp_codec_dev_write(spk, pcm, sizeof pcm);
        esp_codec_dev_close(spk);
    }
}

void sys_beep(void)
{
    uint8_t x = 0;
    if (s_beep_q) xQueueSend(s_beep_q, &x, 0);
}

// ---- 电源 ----

int sys_key_take(void) { return atomic_exchange(&s_key, SYS_KEY_NONE); }

void sys_poweroff(void)
{
    ESP_LOGI(TAG, "power off");
    disp_set_power(false);
    vTaskDelay(pdMS_TO_TICKS(200));   // NVS 每次改都已提交，这里只等屏幕熄灭
    axp_set(AXP_COMMON, 0x01, 0x01);
    for (;;) vTaskDelay(portMAX_DELAY);
}

static void write_batt(ride_state_t *s, void *ctx)
{
    const ride_state_t *b = ctx;
    s->sys_batt = b->sys_batt;
    s->sys_batt_pct = b->sys_batt_pct;
    s->sys_batt_v = b->sys_batt_v;
    s->sys_usb = b->sys_usb;
    s->sys_charging = b->sys_charging;
    s->sys_charged = b->sys_charged;
}

static void poll_batt(void)
{
    uint8_t st[2], pct, v[2];
    if (rd(s_axp, AXP_STATUS1, st, 2)) return;
    // 只在 sys 任务里调。ride_state_t 约 1.8 KB，放栈上会撑爆 3 KB 的 sys 栈（2026-12-08 实机栈溢出）
    static ride_state_t b;
    memset(&b, 0, sizeof b);
    b.sys_usb = st[0] & 0x20;
    b.sys_batt = st[0] & 0x08;
    b.sys_charging = (st[1] >> 5 & 0x03) == 0x01;
    b.sys_charged = b.sys_usb && (st[1] & 0x07) == 4;
    if (b.sys_batt && !rd(s_axp, AXP_BAT_PCT, &pct, 1)) b.sys_batt_pct = pct > 100 ? 100 : pct;
    if (b.sys_batt && !rd(s_axp, AXP_VBAT_H, v, 2)) b.sys_batt_v = ((v[0] & 0x3F) << 8 | v[1]) / 1000.0f;
    ride_state_update(write_batt, &b);
}

// CPU 占用：两次采样之间两个核的空闲任务各跑了多久（FreeRTOS 运行时统计，时钟是 esp_timer 微秒）。
// 要 sdkconfig 开 CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS（它会顺带开 USE_TRACE_FACILITY），
// 计时源用默认的 CONFIG_FREERTOS_RUN_TIME_STATS_USING_ESP_TIMER；没开时 has_cpu 一直是 false。
static void write_cpu(ride_state_t *s, void *ctx)
{
    s->has_cpu = true;
    s->cpu_pct = *(const uint8_t *)ctx;
}

static void poll_cpu(void)
{
#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
    static uint32_t idle0, t0;
    static bool primed;
    uint32_t idle = 0, t = (uint32_t)esp_timer_get_time();
    for (int c = 0; c < portNUM_PROCESSORS; c++) idle += (uint32_t)ulTaskGetIdleRunTimeCounterForCore(c);
    if (primed) {
        int pct = onboard_cpu_pct(idle - idle0, t - t0, portNUM_PROCESSORS);   // 无符号相减，计数器回绕也对
        if (pct >= 0) {
            uint8_t v = (uint8_t)pct;
            ride_state_update(write_cpu, &v);
        }
    }
    idle0 = idle;
    t0 = t;
    primed = true;
#endif
}

#define KEY_QUIET_US 3000000   // 开机头 3 秒不认电源键：开机那一下长按松手前还会报短按、长按，不能当成操作

static void sys_task(void *arg)
{
    int n = 0;
    for (;;) {
        uint8_t irq;
        if (!rd(s_axp, AXP_INTSTS2, &irq, 1) && (irq & 0x0C)) {
            if (esp_timer_get_time() >= KEY_QUIET_US)
                atomic_store(&s_key, (irq & 0x04) ? SYS_KEY_LONG : SYS_KEY_SHORT);
            uint8_t clr = irq & 0x0C;
            wr(s_axp, AXP_INTSTS2, &clr, 1);
        }
        if (n % 20 == 0) poll_cpu();
        if (n++ % 20 == 0) poll_batt();
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void sys_init(void)
{
    load_settings();
    disp_set_brightness(s_bright);
    s_beep_q = xQueueCreate(2, 1);
    xTaskCreate(beep_task, "beep", 4096, NULL, 3, NULL);

    i2c_device_config_t cfg = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = AXP_ADDR,
                               .scl_speed_hz = 400000};
    if (i2c_master_bus_add_device(bsp_i2c_get_handle(), &cfg, &s_axp) != ESP_OK) {
        ESP_LOGE(TAG, "axp2101 add failed");
        return;
    }
    cfg.device_address = RTC_ADDR;
    if (i2c_master_bus_add_device(bsp_i2c_get_handle(), &cfg, &s_rtc) != ESP_OK) s_rtc = NULL;

    // 开机只认长按电源键（docs/operation-logic.md 2.1）。电源芯片碰到下面几种也会上电，这里查出来再关回去：
    // 插 USB（充电器、电脑）会直接上电。只在真正上电（复位原因 POWERON）时查：烧录、崩溃重启时 0x20 还是上次的值。
    // 没电池时不关，否则只插 USB 用不了
    uint8_t on_src = 0, off_src = 0, st = 0;
    rd(s_axp, AXP_PWRON_SRC, &on_src, 1);
    rd(s_axp, AXP_PWROFF_SRC, &off_src, 1);
    rd(s_axp, AXP_STATUS1, &st, 1);
    esp_reset_reason_t rr = esp_reset_reason();
    ESP_LOGI(TAG, "开机：复位原因 %d，上电来源 0x%02x，上次断电 0x%02x，USB %d 电池 %d", rr, on_src, off_src,
             !!(st & 0x20), !!(st & 0x08));
    // 按住开机 1 秒（10）：碰一下、包里挤一下不开机
    axp_set(AXP_KEY_LEVEL, 0x03, 0x02);
    if (rr == ESP_RST_POWERON && (on_src & 0x04) && !(on_src & 0x01) && (st & 0x08)) {
        ESP_LOGW(TAG, "插 USB 自己上的电，不是按电源键：关机，接着充电");
        sys_poweroff();
    }

    axp_set(AXP_ADC_CTRL, 0x01, 0x01);
    axp_set(AXP_BAT_DET, 0x01, 0x01);
    axp_set(AXP_GAUGE_CTRL, 0x08, 0x08);
    // 长按判定 1.5 秒（01），按住 10 秒强制断电（11）
    axp_set(AXP_KEY_LEVEL, 0x3C, 0x10 | 0x0C);
    axp_set(AXP_INTEN2, 0x0C, 0x0C);
    uint8_t clr[3] = {0xFF, 0xFF, 0xFF};
    wr(s_axp, AXP_INTSTS1, clr, 3);

    rtc_load();
    poll_batt();
    xTaskCreate(sys_task, "sys", 3072, NULL, 4, NULL);
    ESP_LOGI(TAG, "ready: bright %d vol %d sleep %d tz %d", s_bright, s_vol, s_sleep, s_tz);
}
