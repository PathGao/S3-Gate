#include "music_mic.h"
#include <math.h>
#include "bsp/esp-bsp.h"
#include "esp_codec_dev.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "disp.h"
#include "music_spec.h"
#include "ride_state.h"
#include "devlink.h"

static const char *TAG = "mic";

#define RATE 16000
#define HOP 800                // 50 ms 一帧，20 Hz
#define FFT_N 512              // 31.25 Hz 一个点
#define MIC_GAIN_DB 30.0f      // ES7210 模拟增益（同小智 1.75 板子的设置）
// 安静门限：最响一段（含倾斜补偿）低于这个 dB 当安静。满幅正弦在 FFT 点上约 42 dB（FFT_N/4），
// -20 dB 约是 -62 dBFS。车里实际底噪要真机看日志里的 peak 再调
#define MIC_FLOOR_DB -20.0f
#define IDLE_MS 150            // 不开麦时多久看一次条件
#define PRIO 2                 // 低于推屏（6）、map2 helper（7）、level/sys（4）
#define STACK 3072

// 声音只在这几块静态缓冲里，下一帧覆盖；按住 BOOT 键录音时例外，见 music_mic.h
static int16_t s_pcm[HOP];
static float s_re[FFT_N], s_im[FFT_N], s_mag[FFT_N / 2 + 1];

typedef struct {
    uint8_t v[MS_BANDS];
    int64_t now;
} mic_ctx_t;

static void mic_fn(ride_state_t *s, void *ctx)
{
    const mic_ctx_t *c = ctx;
    music_spec_apply(s, MS_SRC_MIC, c->v, MS_BANDS, c->now);
}

static bool need_mic(int64_t now)
{
    int64_t ph = music_spec_phone_ms();
    return music_spec_wanted() && disp_is_on() && !(ph && now - ph < MS_FRESH_MS);
}

static void mic_task(void *arg)
{
    esp_codec_dev_handle_t mic = NULL;
    bool open = false, started = false;
    ms_agc_t agc;
    int64_t last = 0, stat_ms = 0;
    uint32_t n_fr = 0, fft_us = 0, all_us = 0, max_us = 0;
    for (;;) {
        int64_t now = esp_timer_get_time() / 1000;
        if (!need_mic(now) && !devlink_mic_wanted()) {   // devlink 录音时也开麦
            if (open) {
                esp_codec_dev_close(mic);   // 关 ES7210 和 I2S 接收通道
                open = false;
                ESP_LOGI(TAG, "off");
            }
            vTaskDelay(pdMS_TO_TICKS(IDLE_MS));
            continue;
        }
        if (!mic) {
            mic = bsp_audio_codec_microphone_init();
            if (!mic) {
                ESP_LOGE(TAG, "init failed, mic spectrum off");
                vTaskDelete(NULL);
            }
        }
        if (!open) {
            esp_codec_dev_sample_info_t fs = {.sample_rate = RATE, .channel = 1, .bits_per_sample = 16};
            if (esp_codec_dev_open(mic, &fs) != ESP_CODEC_DEV_OK) {
                ESP_LOGE(TAG, "open failed");
                vTaskDelay(pdMS_TO_TICKS(1000));
                continue;
            }
            esp_codec_dev_set_in_gain(mic, MIC_GAIN_DB);
            open = true;
            started = false;   // 第一帧有声音才开始写，演示固件在安静时保留演示画面
            ms_agc_init(&agc, MIC_FLOOR_DB);
            last = now;
            ESP_LOGI(TAG, "on");
        }
        if (esp_codec_dev_read(mic, s_pcm, sizeof s_pcm) != ESP_CODEC_DEV_OK) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        if (devlink_mic_feed(s_pcm, HOP)) continue;   // 录音中：这帧归录音，频谱让路
        now = esp_timer_get_time() / 1000;
        int64_t t0 = esp_timer_get_time();
        ms_fft_mag(s_pcm + HOP - FFT_N, FFT_N, s_re, s_im, s_mag);
        int64_t t1 = esp_timer_get_time();
        float band[MS_BANDS];
        ms_bands(s_mag, FFT_N / 2 + 1, (float)RATE / FFT_N, MS_BANDS, band);
        mic_ctx_t c = {.now = now};
        bool any = ms_agc_step(&agc, band, MS_BANDS, (now - last) / 1000.0f, c.v);
        last = now;
        int64_t t2 = esp_timer_get_time();
        if (any) started = true;
        if (started) ride_state_update(mic_fn, &c);

        n_fr++;
        fft_us += (uint32_t)(t1 - t0);
        all_us += (uint32_t)(t2 - t0);
        if (t2 - t0 > max_us) max_us = (uint32_t)(t2 - t0);
        if (now - stat_ms >= 10000) {   // 每 10 秒一行：FFT 和整帧计算的平均耗时、峰值 dB（调安静门限用）
            if (n_fr) ESP_LOGI(TAG, "frames %lu fft %lu us frame %lu us (max %lu) peak %.1f dB", (unsigned long)n_fr,
                               (unsigned long)(fft_us / n_fr), (unsigned long)(all_us / n_fr), (unsigned long)max_us, agc.peak_db);
            stat_ms = now;
            n_fr = fft_us = all_us = max_us = 0;
        }
    }
}

void music_mic_start(void)
{
    xTaskCreatePinnedToCore(mic_task, "mic", STACK, NULL, PRIO, NULL, 0);
}
