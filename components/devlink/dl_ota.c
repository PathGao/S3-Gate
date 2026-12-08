// OTA：WiFi 连手机热点 → HTTP 下载到空闲 OTA 分区 → 核对 sha256 → 关 WiFi → 等安静时刻自动切换重启。
// 状态机在 dl_ota_sm.c（主机测试 test/test_dl_ota_sm.c），这里只做 WiFi、HTTP、flash。
//
//   devlink 任务（每秒 dl_otax_tick）          下载任务（每轮现建，内部 RAM 栈，用完自删）
//   ota 命令 → sm start → 要跑一轮 ─────────▶  开 WiFi（NVS 里的热点）→ HTTP GET → esp_ota_write + sha256
//   tick：退避到点 → 要跑一轮                   每段：sm chunk（被取消/换了会话就收手）
//   tick：待切换且安静 → 设启动分区、重启        收齐：esp_ota_end 校验镜像 + 比 sha256 → sm verified
//                                              失败：sm fail（退避重试，最多 3 次）；无论成败关 WiFi、deinit
//
// WiFi 平时完全不初始化；每轮下载 init、用完 deinit，再删默认事件循环，把内存还回去。
// esp_netif_init 起的 lwIP tcpip 任务没有反初始化接口，第一次 OTA 以后常驻（约 3 KB 栈）。
#include <stdatomic.h>
#include <string.h>
#include "dl_ota_sm.h"
#include "dl_priv.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mbedtls/sha256.h"
#include "nvs.h"

static const char *TAG = "dl_ota";

#define WIFI_WAIT_MS 20000     // 连热点、拿到 IP 最多等 20 秒
#define HTTP_TIMEOUT_MS 10000
#define BUF 4096
#define TASK_STACK 6144        // 内部 RAM：要写 flash
#define TASK_PRIO 2

static SemaphoreHandle_t s_mux;   // 护 s_sm、s_url、s_sha（devlink 任务和下载任务都碰）
static dl_ota_t s_sm;
static char s_url[200];
static uint8_t s_sha[32];
static bool s_need_run;           // 要（再）跑一轮下载
static atomic_bool s_task_on;

void dl_otax_init(void)
{
    s_mux = xSemaphoreCreateMutex();
    dl_ota_init(&s_sm);
}

static void report(const dl_ota_out_t *r, uint32_t sid)
{
    switch (r->act) {
    case DL_OTA_RETRY:
        dl_ota_eventf(sid, "retry", ",\"reason\":\"%s\",\"try\":%d", r->reason, r->tries);
        ESP_LOGW(TAG, "第 %d 次失败（%s），退避后重试", r->tries, r->reason);
        break;
    case DL_OTA_ABORT:
        dl_ota_eventf(sid, "abort", ",\"reason\":\"%s\"", r->reason);
        ESP_LOGW(TAG, "放弃：%s", r->reason);
        break;
    case DL_OTA_SHOW:
        dl_ota_event(sid, "ready");
        ESP_LOGI(TAG, "新固件就绪，等安静时刻、Mac 在线时切换");
        break;
    default:
        break;
    }
}

const char *dl_otax_start(const dl_cmd_t *c)
{
    char ssid[33];
    nvs_handle_t h;
    size_t n = sizeof ssid;
    bool have = false;
    if (nvs_open(DL_NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        have = nvs_get_str(h, "ssid", ssid, &n) == ESP_OK && ssid[0];
        nvs_close(h);
    }
    if (!have) return "no wifi";
    const esp_partition_t *p = esp_ota_get_next_update_partition(NULL);
    if (!p) return "no ota partition";
    xSemaphoreTake(s_mux, portMAX_DELAY);
    dl_ota_out_t r = dl_ota_start(&s_sm, c->sid, c->size, (uint32_t)p->size, dl_now_ms());
    if (r.act == DL_OTA_BEGIN) {
        snprintf(s_url, sizeof s_url, "%s", c->url);
        memcpy(s_sha, c->sha256, sizeof s_sha);
        s_need_run = true;
    }
    xSemaphoreGive(s_mux);
    if (r.act != DL_OTA_BEGIN) return r.reason;
    ESP_LOGI(TAG, "会话 %lu：%lu 字节 → %s", (unsigned long)c->sid, (unsigned long)c->size, p->label);
    return NULL;
}

bool dl_otax_cancel(void)
{
    xSemaphoreTake(s_mux, portMAX_DELAY);
    dl_ota_out_t r = dl_ota_cancel(&s_sm, "cancel");
    uint32_t sid = s_sm.sid;
    s_need_run = false;
    xSemaphoreGive(s_mux);
    report(&r, sid);
    return r.act == DL_OTA_ABORT;   // 下载任务下一段发现会话没了，自己收手
}

// ---------- WiFi ----------
#define GOT_IP BIT0
static EventGroupHandle_t s_wev;
static esp_netif_t *s_netif;
static bool s_netif_inited, s_loop_ours;
static int s_wifi_retries;

static void wifi_ev(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (++s_wifi_retries <= 5) esp_wifi_connect();   // 热点刚开可能要多试几次；超时由 WIFI_WAIT_MS 管
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        xEventGroupSetBits(s_wev, GOT_IP);
    }
}

static void wifi_down(void)
{
    esp_wifi_disconnect();
    esp_wifi_stop();
    esp_wifi_deinit();
    esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_ev);
    esp_event_handler_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_ev);
    if (s_netif) {
        esp_netif_destroy_default_wifi(s_netif);
        s_netif = NULL;
    }
    if (s_loop_ours) {   // 事件循环是我们建的就删掉（它的任务栈在内部 RAM）
        esp_event_loop_delete_default();
        s_loop_ours = false;
    }
    if (s_wev) {
        vEventGroupDelete(s_wev);
        s_wev = NULL;
    }
    ESP_LOGI(TAG, "WiFi 关了，内部堆剩 %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
}

static const char *wifi_up(void)
{
    wifi_config_t wc = {0};
    nvs_handle_t h;
    if (nvs_open(DL_NVS_NS, NVS_READONLY, &h) != ESP_OK) return "no wifi";
    size_t n = sizeof wc.sta.ssid;
    esp_err_t e = nvs_get_str(h, "ssid", (char *)wc.sta.ssid, &n);
    n = sizeof wc.sta.password;
    if (nvs_get_str(h, "pass", (char *)wc.sta.password, &n) != ESP_OK) wc.sta.password[0] = 0;
    nvs_close(h);
    if (e != ESP_OK || !wc.sta.ssid[0]) return "no wifi";
    wc.sta.threshold.authmode = wc.sta.password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;

    if (!s_netif_inited) {
        if (esp_netif_init() != ESP_OK) return "netif";
        s_netif_inited = true;
    }
    e = esp_event_loop_create_default();
    if (e == ESP_OK) s_loop_ours = true;
    else if (e != ESP_ERR_INVALID_STATE) return "event loop";
    s_wev = xEventGroupCreate();
    s_netif = esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    if (!s_wev || !s_netif || esp_wifi_init(&cfg) != ESP_OK) return "wifi init";
    esp_wifi_set_storage(WIFI_STORAGE_RAM);   // 热点账号在我们自己的 NVS 命名空间，不让 WiFi 驱动再存一份
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_ev, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_ev, NULL);
    s_wifi_retries = 0;
    if (esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK || esp_wifi_set_config(WIFI_IF_STA, &wc) != ESP_OK ||
        esp_wifi_start() != ESP_OK || esp_wifi_connect() != ESP_OK)
        return "wifi start";
    EventBits_t b = xEventGroupWaitBits(s_wev, GOT_IP, pdFALSE, pdTRUE, pdMS_TO_TICKS(WIFI_WAIT_MS));
    if (!(b & GOT_IP)) return "hotspot";
    ESP_LOGI(TAG, "连上热点 %s", (const char *)wc.sta.ssid);
    return NULL;
}

// ---------- 下载 ----------
#define CANCELLED ((const char *)1)   // 会话被取消或换了：不算失败，静静收手

static const char *download(uint32_t sid, uint32_t size, const char *url, const uint8_t *sha)
{
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    if (!part) return "no ota partition";
    uint8_t *buf = heap_caps_malloc(BUF, MALLOC_CAP_INTERNAL);   // 写 flash 的源缓冲放内部 RAM
    if (!buf) return "nomem";
    esp_ota_handle_t oh = 0;
    esp_http_client_handle_t hc = NULL;
    mbedtls_sha256_context sc;
    mbedtls_sha256_init(&sc);
    const char *err = NULL;
    uint32_t off = 0;
    int last_pct = -1;

    if (esp_ota_begin(part, size, &oh) != ESP_OK) {   // 按 size 擦需要的扇区
        err = "ota begin";
        goto out;
    }
    esp_http_client_config_t hcfg = {.url = url, .timeout_ms = HTTP_TIMEOUT_MS, .buffer_size = 2048};
    hc = esp_http_client_init(&hcfg);
    if (!hc || esp_http_client_open(hc, 0) != ESP_OK) {
        err = "http open";
        goto out;
    }
    int64_t len = esp_http_client_fetch_headers(hc);
    int status = esp_http_client_get_status_code(hc);
    if (status != 200) {
        err = "http status";
        ESP_LOGW(TAG, "HTTP %d", status);
        goto out;
    }
    if (len > 0 && len != size) {
        err = "length";
        goto out;
    }
    mbedtls_sha256_starts(&sc, 0);
    while (off < size) {
        int n = esp_http_client_read(hc, (char *)buf, BUF);
        if (n < 0) {
            err = "http read";
            goto out;
        }
        if (n == 0) {
            err = "short";
            goto out;
        }
        xSemaphoreTake(s_mux, portMAX_DELAY);
        dl_ota_out_t r = dl_ota_chunk(&s_sm, sid, off, (uint32_t)n, dl_now_ms());
        xSemaphoreGive(s_mux);
        if (r.act != DL_OTA_WRITE) {
            err = r.act == DL_OTA_REQ ? "length" : CANCELLED;
            goto out;
        }
        if (esp_ota_write(oh, buf, (size_t)n) != ESP_OK) {
            err = "flash";
            goto out;
        }
        mbedtls_sha256_update(&sc, buf, (size_t)n);
        off += (uint32_t)n;
        int pct = (int)((uint64_t)off * 100 / size);
        if (pct / 10 != last_pct / 10) {
            last_pct = pct;
            dl_ota_eventf(sid, "recv", ",\"pct\":%d", pct);
        }
    }
    uint8_t got[32];
    mbedtls_sha256_finish(&sc, got);
    bool ok = memcmp(got, sha, 32) == 0;
    if (!ok) ESP_LOGW(TAG, "sha256 对不上");
    esp_err_t ee = esp_ota_end(oh);   // 读回 flash 校验镜像本身（头、段、镜像自带的 sha256）
    oh = 0;
    if (ee != ESP_OK) {
        ESP_LOGW(TAG, "镜像校验失败：%s", esp_err_to_name(ee));
        ok = false;
    }
    xSemaphoreTake(s_mux, portMAX_DELAY);
    dl_ota_out_t r = s_sm.sid == sid ? dl_ota_verified(&s_sm, ok, dl_now_ms()) : (dl_ota_out_t){.act = DL_OTA_NONE};
    xSemaphoreGive(s_mux);
    report(&r, sid);
    err = CANCELLED;   // 已经交给状态机，不再报失败
out:
    if (oh) esp_ota_abort(oh);
    if (hc) {
        esp_http_client_close(hc);
        esp_http_client_cleanup(hc);
    }
    mbedtls_sha256_free(&sc);
    free(buf);
    return err;
}

static void ota_task(void *arg)
{
    xSemaphoreTake(s_mux, portMAX_DELAY);
    uint32_t sid = s_sm.sid, size = s_sm.size;
    static char url[sizeof s_url];
    static uint8_t sha[32];
    memcpy(url, s_url, sizeof url);
    memcpy(sha, s_sha, sizeof sha);
    xSemaphoreGive(s_mux);
    ESP_LOGI(TAG, "下载开始：会话 %lu，内部堆剩 %u", (unsigned long)sid,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    const char *err = wifi_up();
    if (!err) err = download(sid, size, url, sha);
    wifi_down();
    if (err && err != CANCELLED) {
        xSemaphoreTake(s_mux, portMAX_DELAY);
        dl_ota_out_t r = dl_ota_fail(&s_sm, sid, err, dl_now_ms());
        xSemaphoreGive(s_mux);
        report(&r, sid);
    }
    atomic_store(&s_task_on, false);
    vTaskDelete(NULL);
}

// ---------- 新固件自检：WiFi 能不能连上 ----------
// 和下载共用 s_task_on：同一时刻只有一个任务碰 WiFi。连上以后马上关，WiFi 不常开（省电，射频留给 BLE）
enum { WCHK_IDLE, WCHK_RUN, WCHK_OK, WCHK_FAIL };
static atomic_int s_wchk;

static void wifi_check_task(void *arg)
{
    const char *err = wifi_up();
    wifi_down();
    if (err) ESP_LOGW(TAG, "自检：热点连不上（%s）", err);
    else ESP_LOGI(TAG, "自检：热点连上了，拿到 IP，已断开");
    atomic_store(&s_wchk, err ? WCHK_FAIL : WCHK_OK);
    atomic_store(&s_task_on, false);
    vTaskDelete(NULL);
}

bool dl_otax_wifi_check(void)
{
    bool off = false;
    if (!atomic_compare_exchange_strong(&s_task_on, &off, true)) return false;   // 下载任务正在用 WiFi
    atomic_store(&s_wchk, WCHK_RUN);
    if (xTaskCreatePinnedToCore(wifi_check_task, "dl_wchk", TASK_STACK, NULL, TASK_PRIO, NULL, 0) != pdPASS) {
        atomic_store(&s_wchk, WCHK_IDLE);
        atomic_store(&s_task_on, false);
        return false;
    }
    return true;
}

int dl_otax_wifi_result(void)
{
    int r = atomic_load(&s_wchk);
    if (r != WCHK_OK && r != WCHK_FAIL) return -1;
    atomic_store(&s_wchk, WCHK_IDLE);
    return r == WCHK_OK;
}

static void apply(uint32_t sid)
{
    const esp_partition_t *p = esp_ota_get_next_update_partition(NULL);
    esp_err_t e = p ? esp_ota_set_boot_partition(p) : ESP_FAIL;
    if (e != ESP_OK) {
        dl_ota_eventf(sid, "abort", ",\"reason\":\"set boot\"");
        ESP_LOGE(TAG, "设启动分区失败：%s", esp_err_to_name(e));
        return;
    }
    dl_ota_event(sid, "applied");
    ESP_LOGW(TAG, "安静时刻，切到 %s 并重启", p->label);
    dl_before_restart(p->label, sid);
    dl_ui_updating();
    // applied 入队以后，发送只有 devlink 任务（就是这里）在做：先同步把它发给手机，最多等 1 秒，再给协议栈一点时间送出去
    dl_flush_events(1000);
    vTaskDelay(pdMS_TO_TICKS(300));   // 也让「更新中」画出来
    esp_restart();
}

const char *dl_otax_mac_ack(uint32_t sid, int64_t now)
{
    xSemaphoreTake(s_mux, portMAX_DELAY);
    const char *e = dl_ota_mac_ack(&s_sm, sid, now);
    xSemaphoreGive(s_mux);
    return e;
}

void dl_otax_tick(int64_t now, const char *busy, bool phone)
{
    xSemaphoreTake(s_mux, portMAX_DELAY);
    dl_ota_out_t r = dl_ota_tick(&s_sm, now, busy != NULL, phone);
    uint32_t sid = s_sm.sid;
    if (r.act == DL_OTA_BEGIN) s_need_run = true;
    bool run = s_need_run && s_sm.st == DL_OTA_RECV && !atomic_load(&s_task_on);
    if (run) s_need_run = false;
    xSemaphoreGive(s_mux);
    report(&r, sid);
    if (r.act == DL_OTA_PING) dl_event("{\"ev\":\"e2e\",\"sid\":%lu,\"pre\":1}", (unsigned long)sid);
    if (run) {
        atomic_store(&s_task_on, true);
        if (xTaskCreatePinnedToCore(ota_task, "dl_ota", TASK_STACK, NULL, TASK_PRIO, NULL, 0) != pdPASS) {
            atomic_store(&s_task_on, false);
            xSemaphoreTake(s_mux, portMAX_DELAY);
            dl_ota_out_t f = dl_ota_fail(&s_sm, sid, "nomem", now);
            xSemaphoreGive(s_mux);
            report(&f, sid);
        }
    }
    if (r.act == DL_OTA_APPLY) apply(sid);
}
