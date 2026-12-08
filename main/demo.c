// 演示数据：menuconfig 里打开 CONFIG_S3GATE_DEMO 后，不连手机和传感器也能看三种模式的表盘怎么变。
// 一个任务每 200 ms 按时间往 ride_state 写假数据，60 秒一轮：
//   0–6 秒   全部未连接（等待页、「--」）
//   6–10 秒  手机已连接、没导航（ready / 巡航）
//   10–52 秒 导航，每 6 秒换一个方向：R L 稍左 稍右 U S A，距离从 700 m 走到 0
//   52–60 秒 导航中但手机不再发消息，6 秒后出「数据中断」
// 注意：蓝牙（ble.c）同时也在写 ride_state。演示打开时两边会互相覆盖，例如蓝牙的车速仲裁
// 每秒把 speed_src 改回 SPD_NONE。演示只用来看界面，别和真设备一起用。
#include "sdkconfig.h"
#if CONFIG_S3GATE_DEMO
#include <math.h>
#include "demo.h"
#include "ride_state.h"
#include "speed_hist.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define PERIOD_MS 200

static void fill(ride_state_t *s, void *ctx)
{
    float t = *(float *)ctx;
    float c = fmodf(t, 60);
    int64_t now = esp_timer_get_time() / 1000;
    bool linked = c >= 6;

    s->speed_kmh = linked ? 35 + 25 * sinf(t / 7) : 0;
    s->speed_src = linked ? SPD_PHONE : SPD_NONE;
    s->speed_ms = now;
    // 车速历史：蓝牙每秒那拍看到的是 SPD_NONE（被它的仲裁改回去了），演示自己每秒记一次
    static int64_t sampled;
    if (linked) speed_hist_peak(ride_hist_locked(), s->speed_kmh, now);
    if (linked && now / 1000 != sampled) {
        sampled = now / 1000;
        speed_hist_add(ride_hist_locked(), s->speed_kmh, now);
    }

    // 摩托
    s->phone_connected = linked;
    if (c < 52) s->phone_msg_ms = now;
    s->nav_active = c >= 10;
    if (s->nav_active) {
        static const char dirs[] = {'R', 'L', 'l', 'r', 'U', 'S', 'A'};
        int seg = (int)((c - 10) / 6);
        if (seg > 6) seg = 6;
        float k = fmodf(c - 10, 6) / 6;
        s->nav_dir = dirs[seg];
        s->nav_dist_m = s->nav_dir == 'A' ? 0 : (int)(700 * (1 - k));
        s->nav_has_angle = s->nav_dir == 'L' || s->nav_dir == 'R';
        s->nav_angle = s->nav_dir == 'L' ? -120 : 80;
    }

    // 自行车
    s->csc_connected = linked;
    s->cadence_rpm = linked ? 85 + 30 * sinf(t / 3) : 0;
    if (linked) {
        s->trip_km += s->speed_kmh * PERIOD_MS / 3600000.0f;
        s->ride_s = (uint32_t)t;
        if (s->speed_kmh > s->max_kmh) s->max_kmh = s->speed_kmh;
    }

    // 汽车
    s->obd_connected = linked;
    s->rpm = linked ? (int)(800 + 3000 * (1 + sinf(t / 2.5f))) : 0;
    s->coolant_c = (int)fminf(60 + t / 2, 96);
    s->batt_v = 13.8f + 0.6f * sinf(t / 11) - (fmodf(t, 30) > 27 ? 2.2f : 0);
    // 表盘按各项 has_ 标志显示（车不支持的项「--」），演示里转速、水温、电压、油门都当车支持
    s->has_rpm = s->has_coolant = s->has_batt_v = linked;
    s->has_throttle = linked;
    s->throttle_pct = linked ? (int)(10 + 35 * (1 + sinf(t / 2.5f)) / 2) : 0;   // 和转速同相：10–45 %
}

static void demo_task(void *arg)
{
    int64_t t0 = esp_timer_get_time();
    for (;;) {
        float t = (esp_timer_get_time() - t0) / 1e6f;
        ride_state_update(fill, &t);
        vTaskDelay(pdMS_TO_TICKS(PERIOD_MS));
    }
}

void demo_start(void)
{
    xTaskCreate(demo_task, "demo", 3072, NULL, 3, NULL);
}
#endif
