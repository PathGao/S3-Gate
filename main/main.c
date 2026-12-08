#include "esp_log.h"
#include "esp_pm.h"
#include "nvs_flash.h"
#include "disp.h"
#include "mode.h"
#include "app.h"
#include "ble.h"
#include "obd.h"
#include "demo.h"
#include "sdkconfig.h"
#include "imu.h"
#include "level.h"
#include "gforce.h"
#include "lean.h"
#include "onboard.h"
#include "s3link.h"
#include "ride_state.h"
#include "sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "music_mic.h"
#include "devlink.h"
#include <math.h>

static const char *TAG = "s3gate";

// 芯片读数 → 屏幕坐标下的重力（x 向右、y 向下、z 垂直屏幕往里）。2026-12-06 实机标定：
// 竖直摆正时读数约 (1, 0, 0.3)，顺时针转 90° 后约 (0, -1, 0)。
// 静止时加速度计读的是支撑力，和重力反向，这里换算后的结果正好是 (a[1], a[0])。
// 换算是「芯片坐标转到屏幕坐标（R）再取反」：R 把芯片 (x, y, z) 变成 (-y, -x, -z)，是行列式为 1 的旋转。
// 角速度只做旋转、不取反，所以是 R 本身。
static void chip_to_screen(const float a[3], float *gx, float *gy, float *gz)
{
    *gx = a[1];
    *gy = a[0];
    *gz = a[2];
}

static void gyro_to_screen(const float w[3], float out[3])
{
    out[0] = -w[1];
    out[1] = -w[0];
    out[2] = -w[2];
}

typedef struct {
    bool has;
    float lat, lon;
    bool has_lean;
    float lean;
    bool has_cabin;
    int cabin_c;
    bool cabin_ambient;   // 设置键 ctmp = 1：车内温度那格用 OBD 车外温度
} g_msg_t;

static void write_g(ride_state_t *s, void *ctx)
{
    const g_msg_t *m = ctx;
    s->has_g = m->has;
    s->g_lat = m->lat;
    s->g_lon = m->lon;
    s->has_lean = m->has_lean;
    s->lean_deg = m->lean;
    s->has_cabin = m->has_cabin;
    s->cabin_c = m->cabin_c;
    s->cabin_ambient = m->cabin_ambient;
}

#define CABIN_TAU_S 30.0f   // 片上温度平滑：读数本身有 ±0.5 ℃ 的跳动，车内温度变化以分钟计

// 一个任务读 IMU，同一帧读数喂自动调平、G 值、倾角，顺带片上温度。每 5 帧（0.1 秒，和界面刷新一致）
// 看一次，显示的值（G 两位小数、倾角整度、温度整度）变了才写 ride_state，免得表盘白白重画。
static void level_task(void *arg)
{
    level_t lv;
    level_reset(&lv);
    gforce_t gf;
    gforce_reset(&gf);
    lean_t ln;
    lean_reset(&ln);
    g_msg_t g = {0}, sent = {0};
    float chip_c = NAN;
    int n = 0, fails = 0;
    for (;;) {
        imu_sample_t im;
        float gx, gy, gz;
        if (imu_read(&im) == ESP_OK) {
            fails = 0;
            chip_to_screen(im.acc, &gx, &gy, &gz);
            if (n % 25 == 0) {
                ESP_LOGI(TAG, "acc chip=(%.2f %.2f %.2f) rot=%d g=(%.2f %.2f) lean=%.1f chip=%.1fC", im.acc[0],
                         im.acc[1], im.acc[2], lv.shown_deg, g.lat, g.lon, g.lean, chip_c);
            }
            int deg;
            if (level_step(&lv, gx, gy, gz, 0.02f, &deg)) disp_set_rotation(deg);
            g.has = gforce_step(&gf, gx, gy, gz, 0.02f, &g.lat, &g.lon);
            float gs[3] = {gx, gy, gz}, ws[3];
            gyro_to_screen(im.gyr, ws);
            g.has_lean = lean_step(&ln, gs, ws, 0.02f, &g.lean);
            float c = onboard_chip_c(im.temp[0], im.temp[1]);
            chip_c = isnan(chip_c) ? c : chip_c + 0.02f / CABIN_TAU_S * (c - chip_c);
            g.cabin_ambient = s3link_cfg(S3K_CTMP) == 1;   // 1 = 车外温度（OBD 0x46），表盘经 ride_cabin_c() 读 ambient_c
            g.has_cabin = !g.cabin_ambient;
            g.cabin_c = onboard_cabin_c(chip_c, s3link_cfg(S3K_CTOF));
        } else if (++fails >= 25) {
            g.has = g.has_lean = g.has_cabin = false;   // 连续 0.5 秒读不到
        }
        if (++n % 5 == 0 && (g.has != sent.has || lroundf(g.lat * 100) != lroundf(sent.lat * 100) ||
                             lroundf(g.lon * 100) != lroundf(sent.lon * 100) || g.has_lean != sent.has_lean ||
                             lroundf(g.lean) != lroundf(sent.lean) || g.has_cabin != sent.has_cabin ||
                             g.cabin_c != sent.cabin_c || g.cabin_ambient != sent.cabin_ambient)) {
            sent = g;
            ride_state_update(write_g, &sent);
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void app_main(void)
{
#if CONFIG_PM_ENABLE
    // 动态调频（S3）：有任务在跑就 240 MHz，两个核都空着降到 80。不进 light sleep（熄屏还要收蓝牙、看车速亮屏）
    esp_pm_config_t pm = {.max_freq_mhz = 240, .min_freq_mhz = 80, .light_sleep_enable = false};
    esp_err_t pe = esp_pm_configure(&pm);
    if (pe != ESP_OK) ESP_LOGW(TAG, "pm configure failed: %s", esp_err_to_name(pe));
#endif
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    ride_state_init();
    ESP_ERROR_CHECK(disp_init());
    sys_init();
    ble_start();
    // devlink（现场调试回传）：放在 ble_start 之后（发帧要用蓝牙）、app_init 之前（日志钩子越早装越好，
    // 开机快进标记要在 app_init 问之前读好）。界面什么时候算起来由它自己看，不靠调用位置
    devlink_start();
    obd_start();   // 汽车模式直连 OBD 接头（演示模式下不启动）
#if CONFIG_S3GATE_DEMO
    demo_start();
#endif
    ride_mode_t mode = mode_load();
    ESP_LOGI(TAG, "boot mode=%s", mode_name(mode));

    disp_lock(-1);
    app_init();
    disp_unlock();
    ESP_LOGI(TAG, "ui ready");

    music_mic_start();   // 条条表盘的麦克风兜底：平时不开麦，见 music_mic.h
    if (imu_init() == ESP_OK) {
        xTaskCreate(level_task, "level", 4096, NULL, 4, NULL);
    } else {
        ESP_LOGE(TAG, "imu init failed, auto-level, G, lean and cabin temp off");
    }
}
