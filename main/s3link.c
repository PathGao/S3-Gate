#include "s3link.h"
#include "ble.h"
#include "app.h"
#include "mode.h"
#include "ride_model.h"
#include "dial_pref.h"
#include "dial_list.h"
#include "sys.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "nvs.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "s3link";

#define NS "s3gate"
#define HABIT_SAVE_MS (10 * 60 * 1000)   // 踏频习惯最多 10 分钟存一次 NVS

// 本连接是否收过 #SH、订阅掩码。NimBLE 任务写，界面任务只读 ext（单字节，读到旧值最多晚一帧回报）
static s3_link_t s_link;
static s3_cfg_t s_cfg;
static ride_model_t s_model;
static float s_habit_saved;
static int64_t s_habit_ms;

// s3link_tick_locked 准备、s3link_flush 发送
static char s_out[S3_TICK_MAX][S3_MSG_LEN];
static int s_out_n;
static s3_batt_t s_batt;   // V, 上次发的，NimBLE 任务里读写
// 传感器绑定（#SB），NVS 键 b_csc b_hr b_pwr，6 字节 MAC（书写顺序）
static bool s_bound[S3_SB_LIVE];
static uint8_t s_bmac[S3_SB_LIVE][6];

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// ---------- NVS ----------

static void load_cfg(void)
{
    s3cfg_defaults(&s_cfg);
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return;
    for (int k = S3K_UN; k < S3K_NUM_COUNT; k++) {   // br vol slp 的真值在 sys.c
        int32_t v;
        if (nvs_get_i32(h, s3cfg_name(k), &v) == ESP_OK) s_cfg.v[k] = v;
    }
    size_t n = sizeof s_cfg.dt;
    if (nvs_get_str(h, "dt", s_cfg.dt, &n) != ESP_OK) s_cfg.dt[0] = 0;
    n = sizeof s_cfg.gr;
    if (nvs_get_str(h, "gr", s_cfg.gr, &n) != ESP_OK) s_cfg.gr[0] = 0;
    int32_t habit;
    if (nvs_get_i32(h, "habit", &habit) == ESP_OK) s_habit_saved = habit / 10.0f;
    for (int k = 0; k < S3_SB_LIVE; k++) {
        char key[8];
        snprintf(key, sizeof key, "b_%s", s3ext_sb_name(k));
        n = 6;
        s_bound[k] = nvs_get_blob(h, key, s_bmac[k], &n) == ESP_OK && n == 6;
    }
    nvs_close(h);
}

static void save_bind(int k)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    char key[8];
    snprintf(key, sizeof key, "b_%s", s3ext_sb_name(k));
    if (s_bound[k]) nvs_set_blob(h, key, s_bmac[k], 6);
    else nvs_erase_key(h, key);
    nvs_commit(h);
    nvs_close(h);
}

bool s3link_bound(int k, uint8_t mac[6])
{
    if (k < 0 || k >= S3_SB_LIVE || !s_bound[k]) return false;
    memcpy(mac, s_bmac[k], 6);
    return true;
}

void s3link_report_bind(int k, const uint8_t *mac, int state)
{
    char b[48];
    if (s3ext_fmt_bind(b, sizeof b, k, mac, state) > 0) s3link_send(b);
}

static void on_bind(const s3_msg_t *m)
{
    if (m->sb >= S3_SB_LIVE) {   // obd bms tpms：这一版不连，回「未绑定」
        s3link_report_bind(m->sb, NULL, S3_BS_NONE);
        return;
    }
    s_bound[m->sb] = m->has_mac;
    if (m->has_mac) memcpy(s_bmac[m->sb], m->mac, 6);
    save_bind(m->sb);
    ble_sensor_bind(m->sb, m->has_mac ? s_bmac[m->sb] : NULL);   // 回报 G,B
}

static void save_key(int k)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    if (k == S3K_DT) nvs_set_str(h, "dt", s_cfg.dt);
    else if (k == S3K_GR) nvs_set_str(h, "gr", s_cfg.gr);
    else nvs_set_i32(h, s3cfg_name(k), s_cfg.v[k]);
    nvs_commit(h);
    nvs_close(h);
}

static void save_habit(float habit)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_i32(h, "habit", (int32_t)lroundf(habit * 10));
    nvs_commit(h);
    nvs_close(h);
    s_habit_saved = habit;
}

// 设置键 nig 抄进 ride_state，界面任务据此和手机 #n 合成日夜（app.c）
static void night_cfg_fn(ride_state_t *s, void *ctx)
{
    s->night_cfg = (uint8_t)(intptr_t)ctx;
}

static void push_night_cfg(void) { ride_state_update(night_cfg_fn, (void *)(intptr_t)s_cfg.v[S3K_NIG]); }

void s3link_init(void)
{
    load_cfg();
    push_night_cfg();
    ride_model_reset(&s_model, &s_cfg, s_habit_saved);
    s_habit_ms = now_ms();
}

int s3link_wheel_mm(void) { return s_cfg.v[S3K_WHL]; }

int32_t s3link_cfg(int key)
{
    return key >= 0 && key < S3K_NUM_COUNT ? s_cfg.v[key] : 0;
}

// ---------- 发送 ----------

void s3link_send(const char *msg)
{
    if (s3ext_link_may_send(&s_link, msg)) ble_phone_send(msg);
}

void s3link_connect(bool up)
{
    (void)up;
    s3ext_link_reset(&s_link);
    s3ext_batt_reset(&s_batt);
}

void s3link_subscribed(void) { s3ext_batt_reset(&s_batt); }

void s3link_report_mode(int mode)
{
    char b[16];
    snprintf(b, sizeof b, "G,M,%d", mode);
    s3link_send(b);
}

void s3link_report_dial(int mode, int dial)
{
    char b[24];
    snprintf(b, sizeof b, "G,D,%d,%d", mode, dial);
    s3link_send(b);
}

void s3link_report_pal(int mode, int dial, int pal)
{
    char b[24];
    if (s3ext_fmt_pal(b, sizeof b, mode, dial, pal) > 0) s3link_send(b);
}

static char s_ms[160] = "G,MS,0";
static portMUX_TYPE s_ms_mux = portMUX_INITIALIZER_UNLOCKED;

void s3link_report_mapstyle(const char *line)
{
    size_t n = strnlen(line, sizeof s_ms - 1);
    taskENTER_CRITICAL(&s_ms_mux);
    memcpy(s_ms, line, n);
    s_ms[n] = 0;
    taskEXIT_CRITICAL(&s_ms_mux);
    s3link_send(line);
}

static void send_mapstyle(void)
{
    char b[sizeof s_ms];
    taskENTER_CRITICAL(&s_ms_mux);
    memcpy(b, s_ms, sizeof b);
    taskEXIT_CRITICAL(&s_ms_mux);
    s3link_send(b);
}

// #SP?：每个有配色的表盘一条 G,P，最后 G,PE。*pal 由界面任务写，这里只读一个 int
static void send_pals(void)
{
    for (int a = 0; a < g_app_count && a < 3; a++)
        for (int d = 0; d < g_apps[a].dial_count; d++) {
            const dial_t *t = g_apps[a].dials[d];
            if (t->pal && t->pal_n >= 2) s3link_report_pal(a, d, *t->pal);
        }
    s3link_send("G,PE");
}

static void send_hello(void)
{
    s3_hello_t h = {.fw = esp_app_get_description()->version, .mode = mode_load()};
    for (int i = 0; i < 3 && i < g_app_count; i++) {
        h.dial[i] = mode_dial_load((ride_mode_t)i);
        h.count[i] = g_apps[i].dial_count;
    }
    char b[96];
    if (s3ext_fmt_hello(b, sizeof b, &h) > 0) s3link_send(b);
}

// br vol slp 的当前值在 sys.c，回报前同步进表
static void send_key(int k)
{
    s_cfg.v[S3K_BR] = sys_brightness();
    s_cfg.v[S3K_VOL] = sys_volume();
    s_cfg.v[S3K_SLP] = sys_sleep_s();
    char b[96];
    if (s3cfg_fmt(b, sizeof b, &s_cfg, k) > 0) s3link_send(b);
}

static void on_set(const s3_msg_t *m)
{
    int k = s3cfg_find(m->key);
    if (k < 0) return;   // 不认识的键静默忽略（第 6.1 节规则 6）
    if (s3cfg_set(&s_cfg, k, m->val)) {
        if (k == S3K_BR) sys_set_brightness(s_cfg.v[k]);
        else if (k == S3K_VOL) sys_set_volume(s_cfg.v[k]);
        else if (k == S3K_SLP) sys_set_sleep_s(s_cfg.v[k]);
        else save_key(k);
        if (k == S3K_NIG) push_night_cfg();
        if (ride_model_key(k)) ride_model_reset(&s_model, &s_cfg, ride_model_habit(&s_model));
    } else {
        ESP_LOGW(TAG, "bad #SK %s=%s", m->key, m->val);
    }
    send_key(k);   // 不合法也回报当前值，App 以 G,K 为准
}

// 表盘列表（#SL / #SL? / G,DL，docs/phone-app-design.md 6.3）：回报这个模式生效的列表，分片发
static void send_dlist(int mode)
{
    unsigned char l[DLIST_MAX];
    bool custom;
    int n = dial_pref_get(mode, l, &custom);
    char b[96];
    for (int off = 0; off < n; off += DLIST_CHUNK)
        if (s3ext_fmt_dlist(b, sizeof b, mode, custom, l, n, off) > 0) s3link_send(b);
}

// #SL 的分片：每个模式拼一份，收齐（或 #SL,模式,0）才换列表；不管换没换成都回报生效的列表，App 以回报为准
static dlist_rx_t s_dl_rx[3] = {{.total = -1}, {.total = -1}, {.total = -1}};
static void on_dlist(const s3_msg_t *m)
{
    if (m->dl_total == 0) {
        dlist_rx_reset(&s_dl_rx[m->mode]);
        dial_pref_set(m->mode, NULL, 0);
        send_dlist(m->mode);
        return;
    }
    int r = dlist_rx_feed(&s_dl_rx[m->mode], m->dl_total, m->dl_off, m->dl, m->dl_n);
    if (r == 1) dial_pref_set(m->mode, s_dl_rx[m->mode].d, m->dl_total);
    if (r != 0) send_dlist(m->mode);
    if (r < 0) ESP_LOGW(TAG, "#SL 模式 %d 分片接不上（%d/%d），丢掉", m->mode, m->dl_off, m->dl_total);
}

static void reset_fn(ride_state_t *s, void *ctx)
{
    s3ext_reset_trip(s);
}

void s3link_after(const s3_msg_t *m)
{
    char b[24];
    bool ext = s_link.ext;
    s3ext_link_feed(&s_link, m);
    switch (m->kind) {
    case S3_HELLO:
        send_hello();
        send_mapstyle();
        break;
    case S3_SET:
        if (ext) on_set(m);
        break;
    case S3_PAL_QUERY:
        if (ext) send_pals();
        break;
    case S3_SET_QUERY:
        if (!ext) break;
        for (int k = 0; k < S3K_COUNT; k++) send_key(k);
        s3link_send("G,KE");
        break;
    case S3_BIND:
        if (ext) on_bind(m);
        break;
    case S3_DLIST:
        if (ext) on_dlist(m);
        break;
    case S3_DLIST_QUERY:
        if (!ext) break;
        for (int a = 0; a < 3 && a < g_app_count; a++) send_dlist(a);
        s3link_send("G,DLE");
        break;
    case S3_BIND_QUERY:
        if (!ext) break;
        ble_sensor_report_all();
        s3link_send("G,BE");
        break;
    case S3_RESET:
        if (!ext) break;
        if (m->item == 1) ride_state_update(reset_fn, NULL);
        snprintf(b, sizeof b, "G,R,%d", m->item);
        s3link_send(b);
        break;
    default:
        break;
    }
}

// ---------- 每秒 ----------

void s3link_tick_locked(ride_state_t *s, int64_t now)
{
    bool bike = s->ui_mode == RIDE_MODE_BIKE;
    ride_zones_tick(&s_cfg, s);
    ride_model_step(&s_model, &s_cfg, s, bike, now);
    s_out_n = s3ext_tick_msgs(&s_link, s, bike, now, s_out);
    // V, 是原协议通知，不看 #SH（第 6.4 节）
    if (s->phone_connected && s_out_n < S3_TICK_MAX && s3ext_batt_due(&s_batt, s, now, s_out[s_out_n], S3_MSG_LEN) > 0)
        s_out_n++;
}

void s3link_flush(void)
{
    for (int i = 0; i < s_out_n; i++) s3link_send(s_out[i]);
    s_out_n = 0;
    // 踏频习惯变了 1 rpm 以上，且离上次存过了 10 分钟
    float habit = ride_model_habit(&s_model);
    int64_t now = now_ms();
    if (now - s_habit_ms >= HABIT_SAVE_MS) {
        s_habit_ms = now;
        if (fabsf(habit - (s_habit_saved > 0 ? s_habit_saved : RIDE_MODEL_HABIT_DEF)) >= 1) save_habit(habit);
    }
}

bool s3link_want_lg(void) { return s_link.ext && (s_link.sub & S3_SUB_LG); }

void s3link_send_lg(const ride_state_t *s, int64_t now)
{
    char b[64];
    if (s3ext_fmt_lg(b, sizeof b, s, now) > 0) s3link_send(b);
}
