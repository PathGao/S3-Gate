#include "dial_pref.h"
#include "dial_list.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "nvs.h"
#include <string.h>

#define NS "s3gate"
#define MODES 3

static const char *TAG = "dlist";
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static unsigned char s_l[MODES][DLIST_MAX];   // 用户列表（清洗过）；s_n = 0 = 没定过
static int s_n[MODES];
static volatile unsigned s_gen;

static void key(char k[4], int mode)
{
    k[0] = 'd';
    k[1] = 'l';
    k[2] = (char)('0' + mode);
    k[3] = 0;
}

void dial_pref_init(void)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return;
    for (int m = 0; m < MODES; m++) {
        char k[4];
        key(k, m);
        unsigned char raw[DLIST_MAX];
        size_t n = sizeof raw;
        if (nvs_get_blob(h, k, raw, &n) != ESP_OK) continue;
        s_n[m] = dlist_clean(m, raw, (int)n, s_l[m]);   // 换了固件（表盘少了）也不会留下坏下标
        ESP_LOGI(TAG, "模式 %d 用户列表 %d 个（NVS %u 个）", m, s_n[m], (unsigned)n);
    }
    nvs_close(h);
}

int dial_pref_get(int mode, unsigned char *out, bool *custom)
{
    if (mode < 0 || mode >= MODES) {
        if (custom) *custom = false;
        return 0;
    }
    unsigned char l[DLIST_MAX];
    taskENTER_CRITICAL(&s_mux);
    int n = s_n[mode];
    memcpy(l, s_l[mode], (size_t)n);
    taskEXIT_CRITICAL(&s_mux);
    if (custom) *custom = n > 0;
    return dlist_eff(mode, l, n, out);
}

void dial_pref_set(int mode, const unsigned char *l, int n)
{
    if (mode < 0 || mode >= MODES) return;
    unsigned char c[DLIST_MAX];
    int k = n > 0 ? dlist_clean(mode, l, n, c) : 0;
    taskENTER_CRITICAL(&s_mux);
    memcpy(s_l[mode], c, (size_t)k);
    s_n[mode] = k;
    s_gen++;
    taskEXIT_CRITICAL(&s_mux);
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        char kk[4];
        key(kk, mode);
        if (k > 0) nvs_set_blob(h, kk, c, (size_t)k);
        else nvs_erase_key(h, kk);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "手机 #SL：模式 %d %s %d 个", mode, k > 0 ? "用户列表" : "恢复默认", k);
}

unsigned dial_pref_gen(void) { return s_gen; }
