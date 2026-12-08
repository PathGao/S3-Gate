// OBD 客户端：NimBLE 中心连 ELM327 接头 + 一个低优先级任务跑会话。见 obd.h。
//
//   NimBLE 主机任务（ble.c 的扫描回调、本文件的 GAP/GATT 回调）
//       扫到接头 → 连接 → 发现服务 → 找收发特征 → 打开通知 ──EV_READY──┐
//       通知来的字节 → 流缓冲 ──EV_RX──────────────────────────────────┤
//       断开 ──EV_DOWN──────────────────────────────────────────────────┤
//                                                                       ▼
//   obd 任务（优先级 3，低于显示 5/6、map2 7、level/sys 4）：连接状态机 obd_conn、ELM 会话 obd_sess、
//       写命令（直接调 NimBLE 写接口，它自带锁）、写 ride_state、存 NVS
#include "obd.h"
#include "sdkconfig.h"
#include <string.h>
#include <strings.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "host/ble_hs.h"
#include "nvs.h"
#include "ble.h"
#include "elm.h"
#include "fuel.h"
#include "s3ext.h"
#include "s3link.h"
#include "mode.h"
#include "obd_conn.h"
#include "obd_sess.h"
#include "ride_state.h"

static const char *TAG = "obd";

#define NONE BLE_HS_CONN_HANDLE_NONE
#define NS "obd"
#define TASK_PRIO 3
#define TASK_STACK 4096
#define TICK_MS 25
#define RX_BUF 1024                 // 2 的幂
#define RSSI_MIN (-80)              // 没记住接头时只连够近的（同一辆车里），免得连到邻车
#define CONNECT_GUARD_MS 30000      // 发起连接后这么久还没打开通知：断开重来
#define DROP_AFTER_IDLE_MS 15000    // 熄火断开后再连上，车还不回答就这么快断开（obd-adapter.md 7.5 第 2 条）
#define DIRECT_MS 8000              // 按地址直连一次最多等这么久（接头没上电就连不上）
#define DIRECT_REST_MS 2000         // 直连没连上：歇这么久，让扫描跑一下（传感器也要扫），再直连

enum { EV_FOUND = 1, EV_READY = 2, EV_DOWN = 4, EV_RX = 8, EV_SEARCH = 16, EV_FORGET = 32 };

// 接头服务：Vgate iCar Pro 2S 是 18F0（通知 2AF0、写 2AF1），常见 ELM327 BLE 是 FFF0（FFF1、FFF2）、FFE0（FFE1 收发同一个）
static const struct { uint16_t svc, rx, tx; } SVCS[] = {
    {0x18F0, 0x2AF0, 0x2AF1},
    {0xFFF0, 0xFFF1, 0xFFF2},
    {0xFFE0, 0xFFE1, 0xFFE1},
};
#define SVC_N (int)(sizeof SVCS / sizeof SVCS[0])
// 名字前缀（不分大小写）。2S 的 BLE 名是 IOS-Vlink
static const char *const NAMES[] = {"IOS-Vlink", "vLinker", "V-LINK", "VLINK", "iCar", "Vgate", "OBD", "VEEPEAK"};

// ---- 两个任务共用 ----
static bool s_on;                        // 已启动（演示模式下不启动）
static TaskHandle_t s_task;
// 收包环形缓冲（PSRAM）：主机任务只写 head，obd 任务只写 tail。不用 FreeRTOS 流缓冲，它的代码默认进 IRAM（约 1.5 KB 内部 RAM）
static uint8_t *s_ring;
static uint32_t s_head, s_tail;
static volatile bool s_want_scan;        // obd 任务写，主机任务读
static volatile bool s_bound;
static uint8_t s_addr[6];                // 记住的接头地址，NimBLE 顺序（addr.val）
static volatile uint8_t s_addr_type;     // 地址类型（BLE_ADDR_PUBLIC / RANDOM），s_type_ok 时才有效
static volatile bool s_type_ok;          // 知道地址类型：可以不扫描直接连（老版本只存了地址，第一次扫到时补上）
static volatile bool s_direct;           // 正在按地址直连（主机任务写，obd 任务离开扫描状态时据此取消）
static int64_t s_direct_rest;            // 主机任务：这之前不直连
static volatile uint16_t s_conn = NONE;
static volatile uint16_t s_tx;           // 写特征句柄，0 = 还没好
static volatile bool s_tx_rsp;           // 写特征只支持带回应的写

// ---- 只在主机任务 ----
static bool s_connecting;
static int s_svc_pri;
static uint16_t s_svc_start, s_svc_end;
static struct { uint16_t def, val, uuid; uint8_t props; } s_chr[10];
static int s_chr_n;
static uint16_t s_rx_val, s_cccd;
static bool s_rx_ind;                    // 收特征只有 indicate
static bool s_sec_tried;

// ---- 只在 obd 任务 ----
static obd_sess_t *s_sess;               // PSRAM
static elm_rx_t *s_framer;               // PSRAM
static ride_state_t *s_rs;               // 读模式用的副本，PSRAM
static obd_conn_t s_oc;
static uint8_t s_saved_proto;
static bool s_after_idle;                // 上次是熄火主动断开的
// 任务栈在 PSRAM：写闪存时缓存关掉，PSRAM 栈不能用，所以存 NVS 交给 esp_timer 任务（栈在内部 RAM）
static esp_timer_handle_t s_save_timer;
static bool s_save_addr, s_save_proto, s_save_fuel;
static float s_fuel_nvs[2];              // 要存的油耗窗口：升、公里
static fuel_t s_fuel;                    // obd 任务

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }
static void post(uint32_t ev)
{
    if (s_task) xTaskNotify(s_task, ev, eSetBits);
}

// ---------- NVS ----------

static void nvs_load(void)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return;
    size_t n = sizeof s_addr;
    s_bound = nvs_get_blob(h, "addr", s_addr, &n) == ESP_OK && n == sizeof s_addr;
    uint8_t at;
    s_type_ok = s_bound && nvs_get_u8(h, "atype", &at) == ESP_OK;
    if (s_type_ok) s_addr_type = at;
    if (nvs_get_u8(h, "proto", &s_saved_proto) != ESP_OK) s_saved_proto = 0;
    n = sizeof s_fuel_nvs;
    if (nvs_get_blob(h, "fuel", s_fuel_nvs, &n) == ESP_OK && n == sizeof s_fuel_nvs && s_fuel_nvs[0] >= 0 &&
        s_fuel_nvs[1] >= 0 && s_fuel_nvs[1] <= FUEL_WIN_KM) {
        s_fuel.sum_l = s_fuel_nvs[0];
        s_fuel.sum_km = s_fuel_nvs[1];
    }
    nvs_close(h);
}

static void nvs_save(bool addr, bool proto);
static void save_cb(void *arg)
{
    bool a = __atomic_exchange_n(&s_save_addr, false, __ATOMIC_SEQ_CST);
    bool p = __atomic_exchange_n(&s_save_proto, false, __ATOMIC_SEQ_CST);
    bool f = __atomic_exchange_n(&s_save_fuel, false, __ATOMIC_SEQ_CST);
    if (a || p || f) nvs_save(a, p);
    if (f) {
        nvs_handle_t h;
        if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
            nvs_set_blob(h, "fuel", s_fuel_nvs, sizeof s_fuel_nvs);
            nvs_commit(h);
            nvs_close(h);
        }
    }
}

// obd 任务里调：排一次存盘
static void save_later(bool addr, bool proto)
{
    if (addr) __atomic_store_n(&s_save_addr, true, __ATOMIC_SEQ_CST);
    if (proto) __atomic_store_n(&s_save_proto, true, __ATOMIC_SEQ_CST);
    if (!esp_timer_is_active(s_save_timer)) esp_timer_start_once(s_save_timer, 1000);
}

static void nvs_save(bool addr, bool proto)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    if (addr) {
        if (s_bound) nvs_set_blob(h, "addr", s_addr, sizeof s_addr);
        else nvs_erase_key(h, "addr");
        if (s_bound && s_type_ok) nvs_set_u8(h, "atype", s_addr_type);
        else nvs_erase_key(h, "atype");
    }
    if (proto) {
        if (s_saved_proto) nvs_set_u8(h, "proto", s_saved_proto);
        else nvs_erase_key(h, "proto");
    }
    nvs_commit(h);
    nvs_close(h);
}

// ---------- 主机任务：扫描、连接、发现 ----------

static int gap_event(struct ble_gap_event *ev, void *arg);

static void drop(uint16_t conn, int why)
{
    ESP_LOGW(TAG, "setup failed (%d), disconnect", why);
    ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
}

bool obd_ble_want_scan(void) { return s_on && s_want_scan && s_conn == NONE && !s_connecting; }

static bool name_match(const uint8_t *name, int n)
{
    for (size_t i = 0; i < sizeof NAMES / sizeof NAMES[0]; i++) {
        int k = (int)strlen(NAMES[i]);
        if (n >= k && strncasecmp((const char *)name, NAMES[i], k) == 0) return true;
    }
    return false;
}

bool obd_ble_on_disc(const struct ble_gap_disc_desc *d, uint8_t own_addr)
{
    if (!obd_ble_want_scan()) return false;
    bool hit = false;
    if (s_bound) {
        hit = memcmp(d->addr.val, s_addr, 6) == 0;
        if (hit && !s_type_ok) {   // 老版本只存了地址：记下类型，连上以后存盘，下次直接连
            s_addr_type = d->addr.type;
            s_type_ok = true;
        }
    } else if (d->rssi >= RSSI_MIN) {
        struct ble_hs_adv_fields f;
        if (ble_hs_adv_parse_fields(&f, d->data, d->length_data) != 0) return false;
        for (int i = 0; i < f.num_uuids16 && !hit; i++)
            for (int k = 0; k < SVC_N; k++)
                if (ble_uuid_u16(&f.uuids16[i].u) == SVCS[k].svc) hit = true;
        if (!hit && f.name && name_match(f.name, f.name_len)) hit = true;
    }
    if (!hit) return false;
    ble_gap_disc_cancel();
    s_connecting = true;
    int rc = ble_gap_connect(own_addr, &d->addr, 10000, ble_central_params(), gap_event, NULL);
    if (rc != 0) {
        s_connecting = false;
        ESP_LOGW(TAG, "connect rc=%d", rc);
        return false;
    }
    ESP_LOGI(TAG, "found %02X:%02X:%02X:%02X:%02X:%02X rssi=%d%s", d->addr.val[5], d->addr.val[4], d->addr.val[3],
             d->addr.val[2], d->addr.val[1], d->addr.val[0], d->rssi, s_bound ? " (bound)" : "");
    post(EV_FOUND);
    return true;
}

bool obd_ble_direct(uint8_t own_addr)
{
    if (s_direct) return true;
    if (!obd_ble_want_scan() || !s_bound || !s_type_ok || now_ms() < s_direct_rest) return false;
    if (ble_gap_conn_active()) return false;   // 传感器在连：等它
    if (ble_gap_disc_active()) ble_gap_disc_cancel();
    ble_addr_t a = {.type = s_addr_type};
    memcpy(a.val, s_addr, 6);
    s_connecting = true;
    s_direct = true;
    int rc = ble_gap_connect(own_addr, &a, DIRECT_MS, ble_central_params(), gap_event, NULL);
    if (rc != 0) {
        s_connecting = false;
        s_direct = false;
        s_direct_rest = now_ms() + DIRECT_REST_MS;
        ESP_LOGW(TAG, "direct connect rc=%d, scan instead", rc);
        return false;
    }
    return true;
}

static int cccd_cb(uint16_t conn, const struct ble_gatt_error *err, struct ble_gatt_attr *attr, void *arg)
{
    if (err->status == 0) {
        ESP_LOGI(TAG, "notify on, tx=0x%04x%s", s_tx, s_tx_rsp ? " (write with rsp)" : "");
        post(EV_READY);
        return 0;
    }
    // 接头拒绝写 CCCD 且要加密：发起一次加密，不存绑定（加密好了 ENC_CHANGE 里重写）
    if ((err->status == BLE_HS_ERR_ATT_BASE + BLE_ATT_ERR_INSUFFICIENT_AUTHEN ||
         err->status == BLE_HS_ERR_ATT_BASE + BLE_ATT_ERR_INSUFFICIENT_ENC) && !s_sec_tried) {
        s_sec_tried = true;
        ESP_LOGI(TAG, "cccd needs encryption, initiate security");
        if (ble_gap_security_initiate(conn) == 0) return 0;
    }
    drop(conn, err->status);
    return 0;
}

static void write_cccd(uint16_t conn)
{
    static uint8_t v[2];
    v[0] = s_rx_ind ? 2 : 1;
    v[1] = 0;
    if (ble_gattc_write_flat(conn, s_cccd, v, sizeof v, cccd_cb, NULL) != 0) drop(conn, -3);
}

static int dsc_cb(uint16_t conn, const struct ble_gatt_error *err, uint16_t chr_val, const struct ble_gatt_dsc *dsc,
                  void *arg)
{
    if (err->status == 0) {
        if (!s_cccd && ble_uuid_u16(&dsc->uuid.u) == BLE_GATT_DSC_CLT_CFG_UUID16) s_cccd = dsc->handle;
        return 0;
    }
    if (err->status != BLE_HS_EDONE || !s_cccd) {
        drop(conn, err->status ? err->status : -2);
        return 0;
    }
    write_cccd(conn);
    return 0;
}

static int chr_cb(uint16_t conn, const struct ble_gatt_error *err, const struct ble_gatt_chr *chr, void *arg)
{
    if (err->status == 0) {
        if (s_chr_n < (int)(sizeof s_chr / sizeof s_chr[0]))
            s_chr[s_chr_n++] = (typeof(s_chr[0])){chr->def_handle, chr->val_handle, ble_uuid_u16(&chr->uuid.u),
                                                  chr->properties};
        return 0;
    }
    if (err->status != BLE_HS_EDONE) {
        drop(conn, err->status);
        return 0;
    }
    // 先认已知的 UUID，没有就取服务里第一个能通知的、第一个能写的
    int rx = -1, tx = -1;
    const uint8_t N = BLE_GATT_CHR_PROP_NOTIFY | BLE_GATT_CHR_PROP_INDICATE;
    const uint8_t W = BLE_GATT_CHR_PROP_WRITE | BLE_GATT_CHR_PROP_WRITE_NO_RSP;
    for (int i = 0; i < s_chr_n; i++) {
        if (rx < 0 && s_chr[i].uuid == SVCS[s_svc_pri].rx && (s_chr[i].props & N)) rx = i;
        if (tx < 0 && s_chr[i].uuid == SVCS[s_svc_pri].tx && (s_chr[i].props & W)) tx = i;
    }
    for (int i = 0; i < s_chr_n; i++) {
        if (rx < 0 && (s_chr[i].props & N)) rx = i;
        if (tx < 0 && (s_chr[i].props & W)) tx = i;
    }
    if (rx < 0 || tx < 0) {
        drop(conn, -4);
        return 0;
    }
    s_rx_val = s_chr[rx].val;
    s_rx_ind = !(s_chr[rx].props & BLE_GATT_CHR_PROP_NOTIFY);
    s_tx_rsp = !(s_chr[tx].props & BLE_GATT_CHR_PROP_WRITE_NO_RSP);   // 有「写不需回应」就用它，快
    s_tx = s_chr[tx].val;
    uint16_t end = s_svc_end;
    for (int i = 0; i < s_chr_n; i++)
        if (s_chr[i].def > s_chr[rx].def && s_chr[i].def - 1 < end) end = s_chr[i].def - 1;
    ESP_LOGI(TAG, "svc 0x%04x rx 0x%04x tx 0x%04x", SVCS[s_svc_pri].svc, s_chr[rx].uuid, s_chr[tx].uuid);
    if (ble_gattc_disc_all_dscs(conn, s_rx_val, end, dsc_cb, NULL) != 0) drop(conn, -5);
    return 0;
}

static int svc_cb(uint16_t conn, const struct ble_gatt_error *err, const struct ble_gatt_svc *svc, void *arg)
{
    if (err->status == 0) {
        uint16_t u = ble_uuid_u16(&svc->uuid.u);
        for (int k = 0; k < SVC_N; k++)
            if (u == SVCS[k].svc && (s_svc_pri < 0 || k < s_svc_pri)) {
                s_svc_pri = k;
                s_svc_start = svc->start_handle;
                s_svc_end = svc->end_handle;
            }
        return 0;
    }
    if (err->status != BLE_HS_EDONE || s_svc_pri < 0) {
        drop(conn, err->status ? err->status : -1);   // 没有认识的服务：不是 OBD 接头
        return 0;
    }
    s_chr_n = 0;
    if (ble_gattc_disc_all_chrs(conn, s_svc_start, s_svc_end, chr_cb, NULL) != 0) drop(conn, -6);
    return 0;
}

static void ring_put(const uint8_t *p, size_t n)
{
    uint32_t h = s_head, t = __atomic_load_n(&s_tail, __ATOMIC_ACQUIRE);
    for (size_t i = 0; i < n && h - t < RX_BUF; i++) s_ring[h++ % RX_BUF] = p[i];
    __atomic_store_n(&s_head, h, __ATOMIC_RELEASE);
}

static size_t ring_get(uint8_t *b, size_t max)
{
    uint32_t h = __atomic_load_n(&s_head, __ATOMIC_ACQUIRE), t = s_tail;
    size_t n = 0;
    while (t != h && n < max) b[n++] = s_ring[t++ % RX_BUF];
    __atomic_store_n(&s_tail, t, __ATOMIC_RELEASE);
    return n;
}

static void ring_drop(void) { __atomic_store_n(&s_tail, __atomic_load_n(&s_head, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE); }

static int gap_event(struct ble_gap_event *ev, void *arg)
{
    switch (ev->type) {
    case BLE_GAP_EVENT_CONNECT: {
        bool direct = s_direct;
        s_connecting = false;
        s_direct = false;
        if (ev->connect.status != 0) {
            if (direct) {   // 接头没上电、不在旁边：还在「搜索中」，歇一下再直连，中间让扫描跑
                static int64_t log_ms;
                if (now_ms() - log_ms >= 30000) {
                    log_ms = now_ms();
                    ESP_LOGI(TAG, "direct connect %d ms no answer (status=%d)", DIRECT_MS, ev->connect.status);
                }
                s_direct_rest = now_ms() + DIRECT_REST_MS;
                break;
            }
            ESP_LOGW(TAG, "connect failed status=%d", ev->connect.status);
            post(EV_DOWN);
            break;
        }
        s_conn = ev->connect.conn_handle;
        if (direct) post(EV_FOUND);   // 扫描找到的在发起连接时就报了
        s_tx = 0;
        s_svc_pri = -1;
        s_rx_val = s_cccd = 0;
        s_sec_tried = false;
        ble_log_link(direct ? "obd connected (direct)," : "obd connected,", s_conn, -1, -1);
        ble_gattc_exchange_mtu(s_conn, NULL, NULL);
        if (ble_gattc_disc_all_svcs(s_conn, svc_cb, NULL) != 0) drop(s_conn, -7);
        break;
    }
    case BLE_GAP_EVENT_CONN_UPDATE:
        if (ev->conn_update.conn_handle == s_conn) ble_log_link("obd", s_conn, -1, -1);
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        if (ev->disconnect.conn.conn_handle != s_conn) break;
        ESP_LOGI(TAG, "disconnected reason=%d", ev->disconnect.reason);
        s_tx = 0;
        s_conn = NONE;
        post(EV_DOWN);
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        if (ev->enc_change.conn_handle == s_conn && s_cccd) {
            if (ev->enc_change.status == 0) write_cccd(s_conn);
            else drop(s_conn, ev->enc_change.status);
        }
        break;
    case BLE_GAP_EVENT_NOTIFY_RX: {
        if (ev->notify_rx.conn_handle != s_conn || ev->notify_rx.attr_handle != s_rx_val) break;
        uint8_t buf[128];
        uint16_t n = OS_MBUF_PKTLEN(ev->notify_rx.om), off = 0;
        while (off < n) {
            uint16_t k = n - off > sizeof buf ? sizeof buf : n - off;
            os_mbuf_copydata(ev->notify_rx.om, off, k, buf);
            ring_put(buf, k);   // 满了就丢：会话按超时、乱码处理
            off += k;
        }
        post(EV_RX);
        break;
    }
    case BLE_GAP_EVENT_MTU:
        ESP_LOGI(TAG, "mtu=%d", ev->mtu.value);
        break;
    default:
        break;
    }
    return 0;
}

// ---------- obd 任务 ----------

static void send_cmd(const char *cmd, void *ctx)
{
    char b[32];
    int n = snprintf(b, sizeof b, "%s\r", cmd);
    uint16_t conn = s_conn, tx = s_tx;
    if (conn == NONE || !tx) return;
    int rc = s_tx_rsp ? ble_gattc_write_flat(conn, tx, b, n, NULL, NULL) : ble_gattc_write_no_rsp_flat(conn, tx, b, n);
    ESP_LOGD(TAG, "> %s", cmd);
    if (rc != 0) ESP_LOGW(TAG, "write %s rc=%d", cmd, rc);
}

static uint32_t s_nframes;   // 收到的帧数，每 5 秒的汇总行用

static void on_frame(const char *txt, void *ctx)
{
    s_nframes++;
    // 初始化和熄火探测的往来全打出来（装车核对 ATI、ATDPN、支持表）；轮询中的太多，只在 DEBUG 打
    if (s_sess->phase == OBD_PH_INIT || s_sess->phase == OBD_PH_NOECU) {
        char t[96];
        int n = 0;
        for (const char *p = txt; *p && n < (int)sizeof t - 1; p++) t[n++] = *p == '\r' || *p == '\n' ? '|' : *p;
        t[n] = 0;
        ESP_LOGI(TAG, "%s -> %s", s_sess->cmd, t);
    } else {
        ESP_LOGD(TAG, "< %s", txt);
    }
    int ph = s_sess->phase;
    obd_sess_frame(s_sess, txt, *(int64_t *)ctx);
    if (ph != (int)s_sess->phase) ESP_LOGI(TAG, "phase %d -> %d (%s)", ph, s_sess->phase, s_sess->cmd);
}

static uint8_t ui_state(void)
{
    switch (s_oc.st) {
    case OC_OFF: return OBD_UI_OFF;
    case OC_CONNECTING: return OBD_UI_CONNECTING;
    case OC_UP:
        if (s_sess->phase == OBD_PH_LIVE) return OBD_UI_LIVE;
        if (s_sess->phase == OBD_PH_NOECU) return OBD_UI_NO_ECU;
        return OBD_UI_CONNECTING;
    default:
        if (s_oc.idle_drop) return OBD_UI_NO_ECU;
        return s_oc.not_found ? OBD_UI_NOT_FOUND : OBD_UI_SEARCH;
    }
}

typedef struct {
    uint8_t ui;
    obd_vals_t v;
    int range;      // 续航 km，-1 = 没有
    int64_t now;
} push_t;

static void push_fn(ride_state_t *s, void *ctx)
{
    const push_t *p = ctx;
    const obd_vals_t *v = &p->v;
    s->obd_state = p->ui;
    s->obd_connected = p->ui == OBD_UI_LIVE;
    s->has_rpm = v->has_rpm;
    s->rpm = v->has_rpm ? v->rpm : 0;
    s->has_coolant = v->has_cool;
    s->coolant_c = v->has_cool ? v->cool_c : 0;
    s->has_batt_v = v->has_volt;
    s->batt_v = v->has_volt ? v->volt : 0;
    s->has_fuel = v->has_fuel;
    s->fuel_pct = v->has_fuel ? v->fuel_pct : 0;
    s->has_throttle = v->has_thr;
    s->throttle_pct = v->has_thr ? v->thr_pct : 0;
    s->has_intake = v->has_iat;
    s->intake_c = v->has_iat ? v->iat_c : 0;
    s->has_ambient = v->has_amb;
    s->ambient_c = v->has_amb ? v->amb_c : 0;
    s->gear = v->gear;   // 只有 A4 的数字档；P R N D 标准 OBD 没有
    s->fuel_type = v->fuel_type;
    s->rpm_pid = v->rpm_pid;
    s->obd_kmh_ok = v->has_kmh;
    s->obd_kmh = v->kmh;
    s->obd_kmh_ms = v->kmh_ms;
    s->has_load = v->has_load;
    s->load_pct = v->has_load ? v->load_pct : 0;
    s->has_range = p->range >= 0;
    s->range_km = p->range;
    s->has_odo = v->has_odo;
    s->odo_km = v->has_odo ? v->odo_km : 0;
    ble_speed_locked(s, p->now);
}

static void disconnect(void)
{
    uint16_t c = s_conn;
    if (c != NONE) ble_gap_terminate(c, BLE_ERR_REM_USER_CONN_TERM);
}

static void obd_task(void *arg)
{
    static push_t last;
    int64_t mode_ms = 0, push_ms = 0;
    bool car = false;
    last.ui = 0xFF;
    for (;;) {
        uint32_t ev = 0;
        xTaskNotifyWait(0, UINT32_MAX, &ev, pdMS_TO_TICKS(TICK_MS));
        int64_t now = now_ms();

        if (now - mode_ms >= 500) {   // 模式：app.c 每次换页写 ui_mode
            mode_ms = now;
            ride_state_get(s_rs);
            bool c = s_rs->ui_mode == RIDE_MODE_CAR;
            if (c != car) ESP_LOGI(TAG, "car mode %s", c ? "on" : "off");
            car = c;
            oc_mode(&s_oc, car, now);
            if (!car) {   // 离开汽车模式：取消请求、断开，不留后台连接
                if (s_conn != NONE) disconnect();
                else if (s_connecting) ble_gap_conn_cancel();
            }
        }
        if (ev & EV_FORGET) {
            ESP_LOGI(TAG, "forget adapter");
            s_bound = false;
            s_type_ok = false;
            s_saved_proto = 0;
            save_later(true, true);
            disconnect();
            oc_search(&s_oc, now);
        }
        if (ev & EV_SEARCH && s_oc.st != OC_UP && s_oc.st != OC_CONNECTING) oc_search(&s_oc, now);
        if (ev & EV_FOUND) {
            if (s_oc.st == OC_SCAN) oc_found(&s_oc, now);
            else if (s_oc.st != OC_CONNECTING && s_oc.st != OC_UP) disconnect();   // 取消直连没赶上，已经连上了：断开
        }
        if (ev & EV_DOWN) {
            if (s_oc.st == OC_UP || s_oc.st == OC_CONNECTING) oc_fail(&s_oc, now);
            obd_sess_stop(s_sess);
            ring_drop();
        }
        if (ev & EV_READY && s_conn != NONE) {
            ESP_LOGI(TAG, "link ready, internal free %u min %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
            static bool type_saved;
            if (s_bound && s_type_ok && !type_saved) {   // 扫描补上的地址类型存一次（以后直连）
                type_saved = true;
                save_later(true, false);
            }
            oc_ready(&s_oc, now);
            elm_rx_reset(s_framer);
            ring_drop();
            s_sess->saved_proto = s_saved_proto;
            s_sess->drop_after_ms = s_after_idle ? DROP_AFTER_IDLE_MS : 0;
            obd_sess_start(s_sess, now);
        }
        if (s_oc.st == OC_UP) {
            uint8_t b[64];
            size_t n;
            while ((n = ring_get(b, sizeof b)) > 0) elm_rx_feed(s_framer, b, n, on_frame, &now);
            obd_sess_tick(s_sess, now);
            if (s_sess->flush_rx) {   // 超时后丢掉半截回包，免得和下一条拼在一起
                s_sess->flush_rx = false;
                elm_rx_reset(s_framer);
                ring_drop();
            }
            if (s_sess->adapter_ok && !s_bound) {   // 答了 ATI，是 ELM 接头：记住它
                uint16_t c = s_conn;
                struct ble_gap_conn_desc d;
                if (c != NONE && ble_gap_conn_find(c, &d) == 0) {
                    memcpy(s_addr, d.peer_id_addr.val, 6);
                    s_addr_type = d.peer_id_addr.type;
                    s_type_ok = true;
                    s_bound = true;
                    save_later(true, false);
                    ESP_LOGI(TAG, "adapter saved");
                }
            }
            if (s_sess->proto && s_sess->proto != s_saved_proto) {
                s_saved_proto = s_sess->proto;
                save_later(false, true);
                ESP_LOGI(TAG, "protocol %d saved", s_saved_proto);
            }
            if (s_sess->phase == OBD_PH_LIVE) {
                oc_live(&s_oc);
                s_after_idle = false;
            }
            if (s_sess->want_drop) {   // 熄火够久：断开让接头睡，10 分钟内不再连
                ESP_LOGI(TAG, "ignition off, disconnect to let adapter sleep");
                s_sess->want_drop = false;
                s_after_idle = true;
                oc_idle_drop(&s_oc, now);
                obd_sess_stop(s_sess);
                disconnect();
            }
            if (s_sess->want_reconnect) {
                ESP_LOGW(TAG, "init stalled, reconnect");
                s_sess->want_reconnect = false;
                disconnect();
            }
        }
        if (s_oc.st == OC_CONNECTING && now - s_oc.since > CONNECT_GUARD_MS) {
            ESP_LOGW(TAG, "setup timeout");
            if (s_conn != NONE) disconnect();
            else if (s_connecting) ble_gap_conn_cancel();
            oc_fail(&s_oc, now);
        }
        oc_tick(&s_oc, now);
        bool ws = oc_want_scan(&s_oc);
        // 以前在这里重开扫描来清重复过滤表（没记住接头时，第一次信号弱被忽略的接头要等重开才会再报）；
        // 现在控制器每 5 秒自己清一次（CONFIG_BT_CTRL_DUPL_SCAN_CACHE_REFRESH_PERIOD），不用重开。
        // 离开「找接头」时还在按地址直连：取消
        if (!ws && s_want_scan && s_direct) ble_gap_conn_cancel();
        s_want_scan = ws;

        static int64_t sum_ms;
        static uint32_t sum_frames;
        if (s_oc.st == OC_UP && s_sess->phase == OBD_PH_LIVE && now - sum_ms >= 5000) {   // 装车看的汇总行
            obd_vals_t v;
            obd_sess_vals(s_sess, now, &v);
            ESP_LOGI(TAG, "live %.1f/s rpm %d kmh %d cool %d volt %.1f fuel %d thr %d gear %c proto %d%s%s",
                     (s_nframes - sum_frames) * 1000.0 / (now - sum_ms), v.has_rpm ? v.rpm : -1,
                     v.has_kmh ? v.kmh : -1, v.has_cool ? v.cool_c : -99, v.has_volt ? v.volt : -1.0,
                     v.has_fuel ? v.fuel_pct : -1, v.has_thr ? v.thr_pct : -1, v.gear ? v.gear : '-',
                     s_sess->proto, s_sess->locked ? " locked" : "", s_sess->split ? " split" : "");
            sum_ms = now;
            sum_frames = s_nframes;
        }
        push_t p = {.ui = ui_state(), .now = now};
        obd_sess_vals(s_sess, now, &p.v);
        // 油耗、续航：每秒一次（main/fuel.h）
        static int64_t fuel_ms;
        static int range = -1;
        if (now - fuel_ms >= 1000) {
            float dt = fuel_ms ? (now - fuel_ms) / 1000.0f : 0;
            fuel_ms = now;
            fuel_tick(&s_fuel, dt, p.v.has_fuel, p.v.fuel_pct, p.v.has_maf, p.v.maf_gps, p.v.has_kmh, (float)p.v.kmh,
                      s3link_cfg(S3K_FUEL) == 1);
            bool ev = p.v.fuel_type == 8 || (p.v.fuel_type == 0 && p.v.rpm_pid < 0);   // 电车不算续航
            range = fuel_range_km(&s_fuel, s3link_cfg(S3K_TANK), s3link_cfg(S3K_L100), ev);
            if (fuel_want_save(&s_fuel)) {
                fuel_saved(&s_fuel);
                s_fuel_nvs[0] = s_fuel.sum_l;
                s_fuel_nvs[1] = s_fuel.sum_km;
                __atomic_store_n(&s_save_fuel, true, __ATOMIC_SEQ_CST);
                if (!esp_timer_is_active(s_save_timer)) esp_timer_start_once(s_save_timer, 1000);
            }
        }
        p.range = range;
        int64_t kms = p.v.kmh_ms;
        p.v.kmh_ms = last.v.kmh_ms;   // 车速时间戳每拍都变，只按秒刷新
        bool changed = p.ui != last.ui || p.range != last.range || memcmp(&p.v, &last.v, sizeof p.v) != 0;
        p.v.kmh_ms = kms;
        if ((changed && now - push_ms >= 100) || now - push_ms >= 1000) {
            if (p.ui != last.ui) ESP_LOGI(TAG, "state %d", p.ui);
            push_ms = now;
            last = p;
            ride_state_update(push_fn, &p);
        }
    }
}

// ---------- 对外 ----------

#ifdef CONFIG_S3GATE_DEMO
#define DEMO 1
#else
#define DEMO 0
#endif

void obd_start(void)
{
    if (DEMO) {
        ESP_LOGI(TAG, "demo build: OBD off");   // 演示数据写同一批字段，两边不抢
        return;
    }
    nvs_load();
    s_sess = heap_caps_calloc(1, sizeof *s_sess, MALLOC_CAP_SPIRAM);
    s_framer = heap_caps_calloc(1, sizeof *s_framer, MALLOC_CAP_SPIRAM);
    s_rs = heap_caps_calloc(1, sizeof *s_rs, MALLOC_CAP_SPIRAM);
    s_ring = heap_caps_malloc(RX_BUF, MALLOC_CAP_SPIRAM);
    if (!s_sess || !s_framer || !s_rs || !s_ring) {
        ESP_LOGE(TAG, "no memory");
        return;
    }
    s_sess->send = send_cmd;
    oc_init(&s_oc);
    const esp_timer_create_args_t ta = {.callback = save_cb, .name = "obd_nvs"};
    if (esp_timer_create(&ta, &s_save_timer) != ESP_OK) {
        ESP_LOGE(TAG, "timer create failed");
        return;
    }
    s_on = true;
    // 栈和任务控制块都放 PSRAM：内部 RAM 紧（这个任务不碰闪存，存 NVS 走 save_cb）
    if (xTaskCreatePinnedToCoreWithCaps(obd_task, "obd", TASK_STACK, NULL, TASK_PRIO, &s_task, 0,
                                        MALLOC_CAP_SPIRAM) != pdPASS) {
        s_on = false;
        ESP_LOGE(TAG, "task create failed");
        return;
    }
    ESP_LOGI(TAG, "started, %s, proto %d, internal free %u", s_bound ? "adapter bound" : "no adapter yet",
             s_saved_proto, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
}

bool obd_bound(void) { return s_bound; }
void obd_search(void) { post(EV_SEARCH); }
void obd_forget(void) { post(EV_FORGET); }
