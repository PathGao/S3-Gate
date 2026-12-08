#include "ble.h"
#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "ride_state.h"
#include "motonav.h"
#include "phone_apply.h"
#include "csc.h"
#include "hr.h"
#include "pwr.h"
#include "speed.h"
#include "speed_hist.h"
#include "s3ext.h"
#include "s3link.h"
#include "climb_view.h"
#include "smooth.h"
#include "music_spec.h"
#include "obd.h"
#include "bulk_ack.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "devlink.h"

// 所有回调（GATT、GAP、1 秒定时）都跑在 NimBLE 主机任务里，下面的静态变量只在这一个任务里读写，不加锁。

static const char *TAG = "ble";

#define NONE BLE_HS_CONN_HANDLE_NONE
#define TICK_MS 1000
#define MOVING_KMH 1.0f  // 高于这个速度才计骑行时间

// Nordic UART Service：6e40000x-b5a3-f393-e0a9-e50e24dcca9e（字节倒序）
#define NUS_UUID(x) BLE_UUID128_INIT(0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0, \
                                     0x93, 0xf3, 0xa3, 0xb5, x, 0x00, 0x40, 0x6e)
static const ble_uuid128_t NUS_SVC = NUS_UUID(0x01);
static const ble_uuid128_t NUS_RX = NUS_UUID(0x02);
static const ble_uuid128_t NUS_TX = NUS_UUID(0x03);

static uint8_t s_own_addr;
static struct ble_npl_callout s_tick;
static struct ble_npl_callout s_fast;   // G,LG 订阅着时 10 Hz
static bool s_fast_on;
static speed_in_t s_spd[4];  // 各车速来源的最近值，下标 speed_src_t

// 手机
static uint16_t s_phone = NONE;
static uint16_t s_tx_handle;
static bool s_tx_sub;
static mn_bulk_t s_bulk;
static bulk_ack_t s_ack;              // 回不回 K 的账（bulk_ack.h），只在主机任务里碰
static struct ble_npl_callout s_miss; // 缺片回报：一份没收齐、停了 300 ms 再查（bulk_ack.h）
static int64_t s_phone_up_ms;         // 手机连上的时间
static bool s_phone_upd;              // 本连接已经向手机请求过连接间隔
static int s_phone_dle_tx = -1, s_phone_dle_rx = -1;   // 最近一次数据长度变化事件，-1 = 没收到过
static int64_t s_plog_ms;             // 手机连接参数日志：上一行的时间（限频 500 ms）
static bool s_plog_dirty;             // 有一次变化被限频压住了，tick 里补打
static volatile uint32_t s_ntf_fail;  // 通知没发出去的次数（缓冲不够等），tick 每 10 秒报一次

// 传感器（中心）：速度踏频 0x1816、心率 0x180D、功率 0x1818 各一个连接，下标 S3_SB_CSC/HR/PWR。
// 绑定了 MAC（手机 #SB，存 NVS）就只连那一个；没绑定时只有速度踏频照旧连第一个广播 0x1816 的（没手机也能用），
// 心率和功率不绑定不连（docs/phone-app-design.md D2）
typedef struct {
    const char *tag;
    uint16_t svc, meas;          // 服务、测量特征的 16 位 UUID
    uint16_t conn;               // NONE = 没连
    uint16_t end, val, cccd;     // 发现到的句柄
    bool connecting;
    bool bound;                  // 绑定了 MAC
    uint8_t mac[6];              // "AA:BB:.." 书写顺序；NimBLE 的 addr.val 是倒过来的
    bool ever;                   // 绑定后连上过：断开后报「丢失」而不是「搜索中」
    int state;                   // 上次报给手机的 G,B 状态，-1 = 没报过
} sens_t;
static sens_t s_sens[S3_SB_LIVE] = {
    [S3_SB_CSC] = {"csc", 0x1816, 0x2A5B, NONE, .state = -1},
    [S3_SB_HR] = {"hr", 0x180D, 0x2A37, NONE, .state = -1},
    [S3_SB_PWR] = {"pwr", 0x1818, 0x2A63, NONE, .state = -1},
};
static csc_calc_t s_calc;
static smooth_t s_smooth;     // 驾驶平顺度，开机清零（静态变量本来就是 0）
static pwr_calc_t s_pwr;
static int s_hr_bpm;
static int64_t s_hr_ms;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

// 仲裁车速，写进状态。调用方已在 ride_state_update 的锁里。
static void apply_speed(ride_state_t *s, int64_t now)
{
    s_spd[SPD_OBD] = (speed_in_t){s->obd_kmh_ok, s->obd_kmh, s->obd_kmh_ms};   // obd.c 写进 ride_state 的车速
    speed_src_t src = speed_pick(s_spd, now);
    s->speed_src = src;
    s->speed_kmh = src == SPD_NONE ? 0 : s_spd[src].kmh;
    s->speed_ms = src == SPD_NONE ? s->speed_ms : s_spd[src].ms;
    if (s->speed_kmh > s->max_kmh) s->max_kmh = s->speed_kmh;
    if (src != SPD_NONE) speed_hist_peak(ride_hist_locked(), s->speed_kmh, now);   // 两拍之间的瞬时最高
}

// obd.c 写完 OBD 车速后在同一把锁里调
void ble_speed_locked(ride_state_t *s, int64_t now) { apply_speed(s, now); }

static void adv_start(void);
static void scan_start(void);

// ---------- 外设：MotoNav ----------

// 可在任何任务里调（NimBLE 的通知接口自带锁）。界面发 T,M / T,W / T,A 也走这里。
bool ble_phone_send(const char *msg)
{
    if (s_phone == NONE || !s_tx_sub) return false;
    struct os_mbuf *om = ble_hs_mbuf_from_flat(msg, strlen(msg));
    bool ok = om && ble_gatts_notify_custom(s_phone, s_tx_handle, om) == 0;   // 失败时 om 由 NimBLE 释放
    if (!ok) __atomic_add_fetch(&s_ntf_fail, 1, __ATOMIC_RELAXED);
    return ok;
}

// ---------- 连接参数（B1 日志、B8 请求） ----------

const struct ble_gap_conn_params *ble_central_params(void)
{
    // 45 ms（36 × 1.25 ms）：既是手机 15 ms 的 3 倍，也是安卓 HIGH 11.25 ms 的 4 倍，几条连接的锚点少撞车。
    // 发起连接时的扫描和 scan_start 一样 60 ms 里扫 30 ms，给手机连接留空口
    static const struct ble_gap_conn_params p = {
        .scan_itvl = 0x60,
        .scan_window = 0x30,
        .itvl_min = 36,
        .itvl_max = 36,
        .latency = 0,
        .supervision_timeout = 400,   // 4 s（10 ms 单位）
        .min_ce_len = 0,
        .max_ce_len = 0,
    };
    return &p;
}

void ble_log_link(const char *who, uint16_t conn, int dle_tx, int dle_rx)
{
    struct ble_gap_conn_desc d;
    if (conn == NONE || ble_gap_conn_find(conn, &d) != 0) return;
    uint8_t tx = 0, rx = 0;
    if (ble_gap_read_le_phy(conn, &tx, &rx) != 0) tx = rx = 0;   // 0 = 没读到；1 = 1M，2 = 2M，3 = Coded
    unsigned us = d.conn_itvl * 1250u;
    char dle[24] = "没变过（27）";
    if (dle_tx >= 0) snprintf(dle, sizeof dle, "tx %d rx %d", dle_tx, dle_rx);
    ESP_LOGI(TAG, "%s 连接参数：间隔 %u.%02u ms latency %u supervision %u ms PHY tx %u rx %u MTU %u 数据长度 %s", who,
             us / 1000, (us % 1000) / 10, d.conn_latency, d.supervision_timeout * 10u, tx, rx, ble_att_mtu(conn), dle);
}

// 手机连接参数变了：打一行，500 ms 内的多次合成一行（tick 补打最后的状态）
static void phone_link_log(void)
{
    int64_t now = now_ms();
    if (now - s_plog_ms < 500) {
        s_plog_dirty = true;
        return;
    }
    s_plog_ms = now;
    s_plog_dirty = false;
    ble_log_link("phone", s_phone, s_phone_dle_tx, s_phone_dle_rx);
}

// B8：连上 2 秒后（错开安卓连上就做的 MTU、PHY、发现服务）向手机请求 15 ms、latency 0、supervision 4 s。
// 每个连接只请求一次：手机拒了或之后 App 改了优先级都不再要，免得来回协商。
// 现在已经在 11.25–15 ms（App 为大块数据切了 HIGH）就不请求
static void phone_params_maybe(int64_t now)
{
    if (s_phone == NONE || s_phone_upd || now - s_phone_up_ms < 2000) return;
    s_phone_upd = true;
    struct ble_gap_conn_desc d;
    if (ble_gap_conn_find(s_phone, &d) != 0 || (d.conn_itvl >= 9 && d.conn_itvl <= 12)) return;
    struct ble_gap_upd_params p = {.itvl_min = 12, .itvl_max = 12, .latency = 0, .supervision_timeout = 400};
    int rc = ble_gap_update_params(s_phone, &p);
    ESP_LOGI(TAG, "向手机请求连接间隔 15 ms（现在 %u × 1.25 ms）rc=%d", d.conn_itvl, rc);
}

static void phone_msg_fn(ride_state_t *s, void *ctx)
{
    const mn_msg_t *m = ctx;
    int64_t now = now_ms();
    phone_apply(s, m, now);
    if (m->kind == MN_POS || m->kind == MN_SPEED)   // #p 的最后一个字段也是车速
        s_spd[SPD_PHONE] = (speed_in_t){true, (float)m->speed_kmh, now};
    apply_speed(s, now);
}

// S3 扩展命令（#S、#C 开头）：写状态，回包交给 s3link
static void ext_msg_fn(ride_state_t *s, void *ctx)
{
    int64_t now = now_ms();
    s->phone_msg_ms = now;
    s3ext_apply(s, ctx, now);
    apply_speed(s, now);
}

// 导航相关的日志（限频）：方向变了、或者离上一行 5 秒以上才打 MN_NAV；C（清导航）每次都打
static void nav_log(const mn_msg_t *m)
{
    static char dir;
    static int64_t at;
    int64_t now = now_ms();
    if (m->kind == MN_CLEAR) {
        ESP_LOGI(TAG, "导航清掉：手机发 C");
        dir = 0;
    } else if (m->kind == MN_NAV && (m->dir != dir || now - at >= 5000)) {
        ESP_LOGI(TAG, "导航 %c %d m", m->dir, m->dist_m);
        dir = m->dir;
        at = now;
    }
}

// ---- 'M' 大块数据解压挪出主机任务（docs/operation-logic.md 10.10）----
// 主机任务优先级 21，在它里面解一帧（15–35 ms，估计）期间手机还在写，ACL 缓冲可能用完、片被静默丢掉，要等 8 秒整份重发；
// 核 0 的送屏（优先级 6）也被它抢。现在主机任务收齐只把内容交给下面的工作任务（核 0，优先级 4，栈在 PSRAM），
// 解完把结果投回主机任务，由主机任务按 bulk_ack 回 K 或 motonav_bulk_drop。K 没发出去的每秒 tick 补
typedef struct {
    uint8_t type, id;
    bool ok;
    uint32_t gen;
    uint8_t *d;
    size_t len;
} map_job_t;
static QueueHandle_t s_job_q, s_done_q;
static struct ble_npl_event s_done_ev;

static void map_worker(void *arg)
{
    map_job_t j;
    for (;;) {
        if (xQueueReceive(s_job_q, &j, portMAX_DELAY) != pdTRUE) continue;
        j.ok = ride_map_feed(j.type, j.d, j.len);
        ride_map_free(j.d);
        j.d = NULL;
        xQueueSend(s_done_q, &j, portMAX_DELAY);
        ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_done_ev);
    }
}

static void send_k(uint8_t type, uint8_t id)
{
    char k[16];
    snprintf(k, sizeof k, "K,%u,%u", type, id);
    bool sent = ble_phone_send(k);
    if (!sent) ESP_LOGW(TAG, "K,%u,%u 没发出去，下一秒补", type, id);
    bulk_ack_sent(&s_ack, type, id, sent);
}

// 主机任务：工作任务解完的结果
static void map_done(struct ble_npl_event *ev)
{
    map_job_t j;
    while (xQueueReceive(s_done_q, &j, 0) == pdTRUE) {
        switch (bulk_ack_done(&s_ack, j.type, j.id, j.gen, j.ok)) {
        case BA_SEND_K: send_k(j.type, j.id); break;
        case BA_DROP: motonav_bulk_drop(&s_bulk, j.type); break;   // 不回 K：App 8 秒后整份重发，从头收
        default: break;                                            // 过期：已经断开过，或这一类型在收新的一份
        }
    }
}

static void map_resend_owed(void)
{
    uint8_t t, id;
    for (int i = 0; i < BULK_ACK_TYPES; i++)
        if (bulk_ack_owed(&s_ack, i, &t, &id)) send_k(t, id);
}

static void map_worker_start(void)
{
    ble_npl_event_init(&s_done_ev, map_done, NULL);
    s_job_q = xQueueCreate(4, sizeof(map_job_t));
    s_done_q = xQueueCreate(4, sizeof(map_job_t));
    // 不碰 flash（只解压、写 PSRAM），栈可以放 PSRAM
    if (!s_job_q || !s_done_q ||
        xTaskCreatePinnedToCoreWithCaps(map_worker, "mapjob", 6144, NULL, 4, NULL, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
        ESP_LOGE(TAG, "地图解压任务起不来，收齐的大块数据会被丢掉（不回 K）");
        if (s_job_q) vQueueDelete(s_job_q);
        s_job_q = NULL;
    }
}

// ---- 缺片回报（能力位 17，docs/motonav-protocol.md 2.15「缺片回报」）----
// 一份收到一部分、还没收齐（收齐在解的、已回 K 的都不算）
static bool slot_open(uint8_t t)
{
    const mn_bulk_slot_t *s = &s_bulk.slot[t - 1];
    return s->got > 0 && s->got < s->parts && !s->done;
}

static void miss_send(uint8_t t, int64_t now)
{
    static int64_t log_ms;
    static unsigned log_skip;
    const mn_bulk_slot_t *s = &s_bulk.slot[t - 1];
    static char buf[200];   // 只在主机任务里用，不占它的栈
    size_t cap = sizeof buf;
    uint16_t mtu = ble_att_mtu(s_phone);
    if (mtu > 3 && (size_t)mtu - 3 + 1 < cap) cap = (size_t)mtu - 3 + 1;   // 一条通知放得下（+1 是结尾的 0）
    int n = bulk_miss_fmt(buf, cap, t, s->id, s->parts, s->bits);
    bulk_miss_sent(&s_ack, t, now);
    if (n <= 0) return;
    s3link_send(buf);   // 只在本连接收过 #SH 时发；老 App 不认 G,MN，照旧 8 秒整份重发
    if (now - log_ms >= 1000) {
        ESP_LOGI(TAG, "缺片回报 M%u id %u：收到 %u/%u 片（这 1 秒另有 %u 次没打）", t, s->id, s->got, s->parts, log_skip);
        log_ms = now;
        log_skip = 0;
    } else {
        log_skip++;
    }
}

static void miss_check(struct ble_npl_event *ev)
{
    int64_t now = now_ms(), next = 0;
    for (uint8_t t = 1; t <= MN_BULK_TYPES; t++) {
        if (!slot_open(t)) {
            bulk_miss_clear(&s_ack, t);
            continue;
        }
        int64_t w;
        if (bulk_miss_idle(&s_ack, t, now, &w)) miss_send(t, now);
        else if (w > 0 && (next == 0 || w < next)) next = w;
    }
    if (next > 0) ble_npl_callout_reset(&s_miss, ble_npl_time_ms_to_ticks32((uint32_t)next));
}

// 'M' 的一片喂完、这一份还没收齐：最后一片到了还缺就马上报，否则停 300 ms 再查
static void miss_after_chunk(const uint8_t *p, size_t n)
{
    if (n < 15) return;
    uint8_t t = p[1];
    if (t < 1 || t > MN_BULK_TYPES || !slot_open(t) || s_bulk.slot[t - 1].id != p[2]) return;
    uint16_t parts = (uint16_t)(p[3] | p[4] << 8), seq = (uint16_t)(p[5] | p[6] << 8);
    int64_t now = now_ms();
    if (bulk_miss_chunk(&s_ack, t, seq + 1 == parts, now)) miss_send(t, now);
    ble_npl_callout_reset(&s_miss, ble_npl_time_ms_to_ticks32(BULK_MISS_IDLE_MS));
}

static int64_t s_dl_bulk_ms;   // 最近一次收到 'M' 大块数据，devlink 的语音、崩溃转储在 App 发地图块时让路（ble_phone_bulk_ms）

static void on_phone_data(const uint8_t *p, size_t n)
{
    // App 车速不变就不重发 #v，链路上还有消息（含心跳 P）就当车速仍是这个值
    s_spd[SPD_PHONE].ms = now_ms();
    if (n == 0) return;
    if (n > 4 && memcmp(p, "#DL,", 4) == 0) {   // devlink 下行命令，原版 App 不发（docs/devlink.md 第 2 节）
        devlink_on_cmd((const char *)p + 4, n - 4);
        return;
    }
    if (p[0] == 'M') {   // 大块数据：type 2 路线、3 底图、5 全彩帧存进 PSRAM，收齐解码合格才回 K（docs/motonav-protocol.md 2.15）
        __atomic_store_n(&s_dl_bulk_ms, now_ms(), __ATOMIC_RELAXED);
        uint8_t type, id;
        if (!motonav_bulk_feed(&s_bulk, p, n, &type, &id)) {
            miss_after_chunk(p, n);
        } else {
            bulk_miss_clear(&s_ack, type);
            size_t len;
            uint8_t *d = motonav_bulk_take(&s_bulk, type, &len);
            if (d) {   // 刚收齐：交给工作任务解，解完再回 K（map_done）
                map_job_t j = {.type = type, .id = id, .gen = bulk_ack_judging(&s_ack, type, id), .d = d, .len = len};
                if (!s_job_q || xQueueSend(s_job_q, &j, 0) != pdTRUE) {
                    ESP_LOGW(TAG, "地图解压排不上队，type %u 丢掉等重发", type);
                    ride_map_free(d);
                    bulk_ack_done(&s_ack, type, id, j.gen, false);
                    motonav_bulk_drop(&s_bulk, type);
                }
            } else if (bulk_ack_dup(&s_ack, type, id)) {
                send_k(type, id);   // 收齐后的重复片、不存内容的类型（1）：照旧回 K；还在解的不回
            }
        }
        return;
    }
    if (p[0] == 'B') {  // 文字图片：存进 PSRAM，收齐换图
        ride_img_feed(p, n);
        return;
    }
    if (music_spec_is_msg(p, n)) { music_spec_on_phone(p, n, now_ms()); return; }   // #SV 音乐频谱（music_spec.h）
    if (s3ext_is_ext(p, n)) {  // 原版 App 不发 #S、#C 开头的消息，原命令照旧走下面
        static s3_msg_t e;
        s3ext_parse(p, n, &e);
        if (e.kind == S3_SET) ESP_LOGI(TAG, "#SK %s=%s", e.key, e.val);
        ride_state_update(ext_msg_fn, &e);
        s3link_after(&e);
        return;
    }
    static mn_msg_t m;  // 1 KB 多，不放主机任务的栈上
    motonav_parse_text(p, n, &m);
    ride_state_update(phone_msg_fn, &m); // 心跳 P 也要更新 phone_msg_ms
    nav_log(&m);
    if (m.kind == MN_CLEAR) ride_img_clear(0, 2);  // 路名、底部信息、来电人；天气栏留着
    if (m.kind == MN_CLEAR || m.kind == MN_GHOST_OFF) ride_map_ghost_clear();
    if (m.kind == MN_CRUISE && m.on) {   // 进巡航（不在导航中才算）：路名、底部信息栏是上一次导航的，清掉显示「--」
        static ride_state_t st;
        ride_state_get(&st);
        if (st.cruise && !st.nav_active) ride_img_clear(0, 1);
    }   // #o、退出导航：原路线（type 4）不再画
}

static int nus_access(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    static uint8_t buf[512];
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_READ_NOT_PERMITTED;
    uint16_t n = OS_MBUF_PKTLEN(ctxt->om);
    if (n > sizeof buf) n = sizeof buf;
    os_mbuf_copydata(ctxt->om, 0, n, buf);
    on_phone_data(buf, n);
    return 0;
}

static const struct ble_gatt_svc_def s_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &NUS_SVC.u,
        .characteristics = (struct ble_gatt_chr_def[]){
            {.uuid = &NUS_RX.u, .access_cb = nus_access,
             .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP},
            {.uuid = &NUS_TX.u, .access_cb = nus_access,
             .flags = BLE_GATT_CHR_F_NOTIFY, .val_handle = &s_tx_handle},
            {0},
        },
    },
    {0},
};

static void phone_conn_fn(ride_state_t *s, void *ctx)
{
    bool up = (bool)(intptr_t)ctx;
    s->phone_connected = up;
    if (!up) {
        if (s->nav_active) ESP_LOGI(TAG, "导航清掉：蓝牙断开");
        phone_nav_reset(s);  // 断开即清导航，界面回等待页
        s->call_on = false;
        s->pos_ok = false;
        s_spd[SPD_PHONE].valid = false;
    }
    apply_speed(s, now_ms());
}

static int phone_gap_event(struct ble_gap_event *ev, void *arg)
{
    switch (ev->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (ev->connect.status != 0) {
            adv_start();
            break;
        }
        s_phone = ev->connect.conn_handle;
        s_tx_sub = false;
        s_phone_up_ms = now_ms();
        s_phone_upd = false;
        s_phone_dle_tx = s_phone_dle_rx = -1;
        s_plog_ms = 0;
        ble_log_link("phone connected,", s_phone, -1, -1);
        s3link_connect(true);
        s_bulk.alloc = ride_map_alloc;
        s_bulk.free = ride_map_free;
        motonav_bulk_reset(&s_bulk);
        bulk_ack_reset(&s_ack);
        ride_state_update(phone_conn_fn, (void *)1);
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "phone disconnected, reason=%d", ev->disconnect.reason);
        s_phone = NONE;
        s_tx_sub = false;
        s3link_connect(false);
        bulk_ack_reset(&s_ack);
        ride_state_update(phone_conn_fn, (void *)0);
        ride_img_clear(0, 2);
        adv_start();
        break;
    case BLE_GAP_EVENT_SUBSCRIBE:
        if (ev->subscribe.attr_handle == s_tx_handle) {
            s_tx_sub = ev->subscribe.cur_notify;
            // 不做配对：订阅后发一次 U,1，App 记住这块屏并补发全部状态
            if (s_tx_sub) {
                ble_phone_send("U,1");
                s3link_subscribed();   // 下一秒发 V,
            }
        }
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        if (s_phone == NONE) adv_start();
        break;
    case BLE_GAP_EVENT_MTU:
        phone_link_log();
        break;
    case BLE_GAP_EVENT_CONN_UPDATE:
        if (ev->conn_update.status != 0) ESP_LOGI(TAG, "phone 连接参数更新失败 status=%d", ev->conn_update.status);
        phone_link_log();
        break;
    case BLE_GAP_EVENT_PHY_UPDATE_COMPLETE:
        if (ev->phy_updated.status != 0) ESP_LOGI(TAG, "phone PHY 更新失败 status=%d", ev->phy_updated.status);
        phone_link_log();
        break;
    case BLE_GAP_EVENT_DATA_LEN_CHG:   // 这个事件的 conn_handle 字段 NimBLE 没填，靠回调本身认是手机
        s_phone_dle_tx = ev->data_len_chg.max_tx_octets;
        s_phone_dle_rx = ev->data_len_chg.max_rx_octets;
        phone_link_log();
        break;
    default:
        break;
    }
    return 0;
}

static void adv_start(void)
{
    if (s_phone != NONE || ble_gap_adv_active()) return;
    // 广播包放服务 UUID（App 只按它找设备），名字放扫描应答
    struct ble_hs_adv_fields f = {0};
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    f.uuids128 = &NUS_SVC;
    f.num_uuids128 = 1;
    f.uuids128_is_complete = 1;
    int rc = ble_gap_adv_set_fields(&f);
    struct ble_hs_adv_fields r = {0};
    const char *name = ble_svc_gap_device_name();
    r.name = (const uint8_t *)name;
    r.name_len = strlen(name);
    r.name_is_complete = 1;
    if (rc == 0) rc = ble_gap_adv_rsp_set_fields(&r);
    struct ble_gap_adv_params p = {.conn_mode = BLE_GAP_CONN_MODE_UND, .disc_mode = BLE_GAP_DISC_MODE_GEN};
    if (rc == 0) rc = ble_gap_adv_start(s_own_addr, NULL, BLE_HS_FOREVER, &p, phone_gap_event, NULL);
    if (rc != 0) ESP_LOGW(TAG, "adv start rc=%d", rc);
}

// ---------- 中心：速度踏频、心率、功率 ----------

static bool sens_live(const sens_t *t) { return t->conn != NONE && t->cccd != 0; }

// 写进 ride_state 的连接标记和读数。调用方已在锁里
static void sens_apply(ride_state_t *s, int64_t now)
{
    s->csc_connected = sens_live(&s_sens[S3_SB_CSC]);
    if (!s->csc_connected) {
        s_spd[SPD_CSC].valid = false;
        s->cadence_rpm = 0;
    }
    s->has_hr = sens_live(&s_sens[S3_SB_HR]) && s_hr_ms && now - s_hr_ms < HR_STALE_MS;
    s->hr_bpm = s->has_hr ? s_hr_bpm : 0;
    s->has_power = sens_live(&s_sens[S3_SB_PWR]);
    s->power_w = s->has_power ? pwr_avg3(&s_pwr, now) : 0;
    s->power_bal = s->has_power ? pwr_bal(&s_pwr, now) : 0;
}

static void sens_fn(ride_state_t *s, void *ctx)
{
    int64_t now = now_ms();
    sens_apply(s, now);
    apply_speed(s, now);
}

// G,B 的当前状态
static int sens_state(const sens_t *t)
{
    if (!t->bound) return S3_BS_NONE;
    if (sens_live(t)) return S3_BS_CONN;
    return t->ever ? S3_BS_LOST : S3_BS_SEARCH;
}

// 状态变了（或 force）就报给手机
static void sens_report(int k, bool force)
{
    sens_t *t = &s_sens[k];
    int st = sens_state(t);
    if (!force && st == t->state) return;
    t->state = st;
    s3link_report_bind(k, t->bound ? t->mac : NULL, st);
}

static void csc_fn(ride_state_t *s, void *ctx)
{
    const float *meters = ctx;
    int64_t now = now_ms();
    sens_apply(s, now);
    if (s->csc_connected && meters) {  // 来了一次测量
        s_spd[SPD_CSC] = (speed_in_t){true, s_calc.speed_kmh, now};
        s->cadence_rpm = s_calc.cadence_rpm;
    }
    apply_speed(s, now);
    // 用传感器时里程按轮圈数差算
    if (meters && s->speed_src == SPD_CSC) s->trip_km += *meters / 1000.0f;
    // 轮速累计里程（D, 回传）和坡上剩余距离推进
    if (meters && *meters > 0) s->wheel_m += *meters;
    climb_view_wheel(s);
}

static void sens_fail(uint16_t conn, int status)
{
    ESP_LOGW(TAG, "sensor discovery failed status=%d", status);
    ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
}

static int sens_dsc_cb(uint16_t conn, const struct ble_gatt_error *err, uint16_t chr_val,
                       const struct ble_gatt_dsc *dsc, void *arg)
{
    sens_t *t = arg;
    if (err->status == 0) {
        if (!t->cccd && ble_uuid_u16(&dsc->uuid.u) == BLE_GATT_DSC_CLT_CFG_UUID16) t->cccd = dsc->handle;
        return 0;
    }
    if (err->status != BLE_HS_EDONE || !t->cccd) {
        sens_fail(conn, err->status);
        return 0;
    }
    static const uint8_t on[2] = {1, 0};
    int rc = ble_gattc_write_flat(conn, t->cccd, on, sizeof on, NULL, NULL);
    if (rc != 0) {
        t->cccd = 0;
        sens_fail(conn, rc);
        return 0;
    }
    ESP_LOGI(TAG, "%s subscribed", t->tag);
    if (t->bound) t->ever = true;
    ride_state_update(sens_fn, NULL);
    sens_report(t - s_sens, false);
    return 0;
}

static int sens_chr_cb(uint16_t conn, const struct ble_gatt_error *err, const struct ble_gatt_chr *chr, void *arg)
{
    sens_t *t = arg;
    if (err->status == 0) {
        t->val = chr->val_handle;
        return 0;
    }
    if (err->status != BLE_HS_EDONE || !t->val) {
        sens_fail(conn, err->status);
        return 0;
    }
    int rc = ble_gattc_disc_all_dscs(conn, t->val, t->end, sens_dsc_cb, t);
    if (rc != 0) sens_fail(conn, rc);
    return 0;
}

static int sens_svc_cb(uint16_t conn, const struct ble_gatt_error *err, const struct ble_gatt_svc *svc, void *arg)
{
    sens_t *t = arg;
    static uint16_t start;
    if (err->status == 0) {
        start = svc->start_handle;
        t->end = svc->end_handle;
        return 0;
    }
    if (err->status != BLE_HS_EDONE || !t->end) {
        sens_fail(conn, err->status);
        return 0;
    }
    ble_uuid16_t meas = BLE_UUID16_INIT(0);
    meas.value = t->meas;
    int rc = ble_gattc_disc_chrs_by_uuid(conn, start, t->end, &meas.u, sens_chr_cb, t);
    if (rc != 0) sens_fail(conn, rc);
    return 0;
}

static bool adv_has_uuid(const struct ble_gap_disc_desc *d, uint16_t uuid)
{
    struct ble_hs_adv_fields f;
    if (ble_hs_adv_parse_fields(&f, d->data, d->length_data) != 0) return false;
    for (int i = 0; i < f.num_uuids16; i++)
        if (ble_uuid_u16(&f.uuids16[i].u) == uuid) return true;
    return false;
}

// 广播地址和绑定的 MAC 是不是同一台（NimBLE 的 addr.val 是倒序）
static bool addr_is(const ble_addr_t *a, const uint8_t mac[6])
{
    for (int i = 0; i < 6; i++)
        if (a->val[5 - i] != mac[i]) return false;
    return true;
}

// 这个槽要不要现在去找设备
static bool sens_wanted(const sens_t *t)
{
    return t->conn == NONE && !t->connecting && (t->bound || t == &s_sens[S3_SB_CSC]);
}

// 这条广播该连给哪个槽，没有返回 NULL
static sens_t *sens_match(const struct ble_gap_disc_desc *d)
{
    for (int k = 0; k < S3_SB_LIVE; k++) {
        sens_t *t = &s_sens[k];
        if (!sens_wanted(t)) continue;
        if (t->bound ? addr_is(&d->addr, t->mac) : adv_has_uuid(d, t->svc)) return t;
    }
    return NULL;
}

static int sens_gap_event(struct ble_gap_event *ev, void *arg)
{
    sens_t *t = arg;
    switch (ev->type) {
    case BLE_GAP_EVENT_CONNECT:
        t->connecting = false;
        if (ev->connect.status != 0) {
            scan_start();
            break;
        }
        t->conn = ev->connect.conn_handle;
        ble_log_link(t->tag, t->conn, -1, -1);
        t->end = t->val = t->cccd = 0;
        if (t == &s_sens[S3_SB_CSC]) csc_reset(&s_calc);
        if (t == &s_sens[S3_SB_PWR]) pwr_reset(&s_pwr);
        if (t == &s_sens[S3_SB_HR]) s_hr_ms = 0;
        {
            ble_uuid16_t svc = BLE_UUID16_INIT(0);
            svc.value = t->svc;
            if (ble_gattc_disc_svc_by_uuid(t->conn, &svc.u, sens_svc_cb, t) != 0) sens_fail(t->conn, -1);
        }
        scan_start();   // 还有别的传感器要找
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "%s disconnected, reason=%d", t->tag, ev->disconnect.reason);
        t->conn = NONE;
        t->cccd = 0;
        ride_state_update(t == &s_sens[S3_SB_CSC] ? csc_fn : sens_fn, NULL);
        sens_report(t - s_sens, false);
        scan_start();
        break;
    case BLE_GAP_EVENT_CONN_UPDATE:
        ble_log_link(t->tag, t->conn, -1, -1);
        break;
    case BLE_GAP_EVENT_NOTIFY_RX: {
        if (ev->notify_rx.conn_handle != t->conn || ev->notify_rx.attr_handle != t->val) break;
        uint8_t buf[32];
        uint16_t n = OS_MBUF_PKTLEN(ev->notify_rx.om);
        if (n > sizeof buf) n = sizeof buf;
        os_mbuf_copydata(ev->notify_rx.om, 0, n, buf);
        int64_t now = now_ms();
        if (t == &s_sens[S3_SB_CSC]) {
            csc_meas_t m;
            if (!csc_parse(buf, n, &m)) break;
            s_calc.wheel_mm = (uint16_t)s3link_wheel_mm();
            float meters = csc_feed(&s_calc, &m, now);
            ride_state_update(csc_fn, &meters);
        } else if (t == &s_sens[S3_SB_HR]) {
            if (!hr_parse(buf, n, &s_hr_bpm)) break;
            s_hr_ms = now;
            ride_state_update(sens_fn, NULL);
        } else {
            pwr_meas_t m;
            if (!pwr_parse(buf, n, &m)) break;
            pwr_feed(&s_pwr, &m, now);
            ride_state_update(sens_fn, NULL);
        }
        break;
    }
    default:
        break;
    }
    return 0;
}

static int scan_event(struct ble_gap_event *ev, void *arg)
{
    if (ev->type != BLE_GAP_EVENT_DISC) return 0;   // DISC_COMPLETE：定时器发现没在扫会重扫
    if (obd_ble_on_disc(&ev->disc, s_own_addr)) return 0;   // 汽车模式的 OBD 接头（obd.c 自己连）
    sens_t *t = sens_match(&ev->disc);
    if (!t) return 0;
    ble_gap_disc_cancel();
    t->connecting = true;
    if (ble_gap_connect(s_own_addr, &ev->disc.addr, 10000, ble_central_params(), sens_gap_event, t) != 0) {
        t->connecting = false;
        scan_start();
    }
    return 0;
}

static void scan_start(void)
{
    if (obd_ble_direct(s_own_addr)) return;   // 记住了地址的 OBD 接头：直接按地址连，不扫
    bool want = false;
    for (int k = 0; k < S3_SB_LIVE; k++) want |= sens_wanted(&s_sens[k]);
    want |= obd_ble_want_scan();
    if (!want || ble_gap_disc_active() || ble_gap_conn_active()) return;
    // 主动扫描，50% 占空比，给手机连接留出空口时间
    struct ble_gap_disc_params p = {.itvl = 0x60, .window = 0x30, .filter_duplicates = 1};
    int rc = ble_gap_disc(s_own_addr, BLE_HS_FOREVER, &p, scan_event, NULL);
    if (rc != 0) ESP_LOGW(TAG, "scan start rc=%d", rc);
}

// 手机 #SB 改了绑定（s3link 已存 NVS）：连着的不是新 MAC 就断开，重新找
void ble_sensor_bind(int k, const uint8_t *mac)
{
    if (k < 0 || k >= S3_SB_LIVE) return;
    sens_t *t = &s_sens[k];
    bool same = mac && t->bound && memcmp(t->mac, mac, 6) == 0;
    if (!same) {
        t->bound = mac != NULL;
        if (mac) memcpy(t->mac, mac, 6);
        t->ever = false;
        if (t->conn != NONE) ble_gap_terminate(t->conn, BLE_ERR_REM_USER_CONN_TERM);
        if (t->connecting) ble_gap_conn_cancel();
    }
    sens_report(k, true);
    scan_start();
}

void ble_sensor_report_all(void)
{
    for (int k = 0; k < S3_SB_LIVE; k++) sens_report(k, true);
}

// ---------- 每秒：过期判断、里程、时长，补漏重连 ----------

static void tick_fn(ride_state_t *s, void *ctx)
{
    int64_t now = now_ms();
    csc_tick(&s_calc, now);
    sens_apply(s, now);   // 心率、3 秒功率的过期
    if (s_spd[SPD_CSC].valid) s_spd[SPD_CSC].kmh = s_calc.speed_kmh;
    if (s->csc_connected) s->cadence_rpm = s_calc.cadence_rpm;
    apply_speed(s, now);
    // 不用传感器时，里程按当前来源的速度 × 时间累加
    if (s->speed_src != SPD_NONE && s->speed_src != SPD_CSC)
        s->trip_km += s->speed_kmh * (TICK_MS / 1000.0f) / 3600.0f;
    if (s->speed_kmh > MOVING_KMH) s->ride_s += TICK_MS / 1000;
    // 车速历史：每秒一个样本，不管屏幕亮不亮、在看哪个表盘（没有车速的秒不记，曲线断开）
    if (s->speed_src != SPD_NONE) speed_hist_add(ride_hist_locked(), s->speed_kmh, now);
    // 驾驶平顺度：板载加速度计的 G 值 + 车速，每秒判一次（smooth.h）
    smooth_tick(&s_smooth, s->speed_src != SPD_NONE, s->speed_kmh, s->has_g, s->g_lat, s->g_lon, &s->smooth_pct,
                &s->smooth_min);
    s3link_tick_locked(s, now);  // 骑行模型一步，准备 G,LR / G,LM / D,
}

// G,LG：订阅着时每 0.1 秒一条
static void fast_tick(struct ble_npl_event *ev)
{
    static ride_state_t s;  // 1 KB 多，不放主机任务的栈上
    s_fast_on = s3link_want_lg();
    if (!s_fast_on) return;
    ride_state_get(&s);
    s3link_send_lg(&s, now_ms());
    ble_npl_callout_reset(&s_fast, ble_npl_time_ms_to_ticks32(100));
}

static void tick(struct ble_npl_event *ev)
{
    adv_start();
    scan_start();
    ride_state_update(tick_fn, NULL);
    s3link_flush();
    map_resend_owed();
    int64_t now = now_ms();
    phone_params_maybe(now);
    if (s_plog_dirty && now - s_plog_ms >= 500) phone_link_log();
    static int64_t fail_ms;
    if (now - fail_ms >= 10000) {
        fail_ms = now;
        uint32_t f = __atomic_exchange_n(&s_ntf_fail, 0, __ATOMIC_RELAXED);
        if (f) ESP_LOGW(TAG, "10 秒内 %u 条通知没发出去（通知缓冲不够等）", (unsigned)f);
    }
    if (!s_fast_on && s3link_want_lg()) {
        s_fast_on = true;
        ble_npl_callout_reset(&s_fast, ble_npl_time_ms_to_ticks32(100));
    }
    ble_npl_callout_reset(&s_tick, ble_npl_time_ms_to_ticks32(TICK_MS));
}

// ---------- 启动 ----------

static void on_sync(void)
{
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &s_own_addr);
    adv_start();
    scan_start();
    ble_npl_callout_init(&s_tick, nimble_port_get_dflt_eventq(), tick, NULL);
    ble_npl_callout_init(&s_fast, nimble_port_get_dflt_eventq(), fast_tick, NULL);
    ble_npl_callout_init(&s_miss, nimble_port_get_dflt_eventq(), miss_check, NULL);
    ble_npl_callout_reset(&s_tick, ble_npl_time_ms_to_ticks32(TICK_MS));
}

static void on_reset(int reason)
{
    ESP_LOGW(TAG, "host reset reason=%d", reason);
}

static void host_task(void *arg)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

static void set_name_fn(ride_state_t *s, void *ctx)
{
    snprintf(s->ble_name, sizeof s->ble_name, "%s", (const char *)ctx);
}

void ble_start(void)
{
    s3link_init();
    for (int k = 0; k < S3_SB_LIVE; k++) s_sens[k].bound = s3link_bound(k, s_sens[k].mac);
    if (nimble_port_init() != ESP_OK) {
        ESP_LOGE(TAG, "nimble init failed");
        return;
    }
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ESP_ERROR_CHECK(ble_gatts_count_cfg(s_svcs));
    ESP_ERROR_CHECK(ble_gatts_add_svcs(s_svcs));

    // 名字 MotoNav-XXXX，XXXX 取蓝牙 MAC 后两字节
    uint8_t mac[6];
    char name[16];
    esp_read_mac(mac, ESP_MAC_BT);
    snprintf(name, sizeof name, "S3-Gate-%02X%02X", mac[4], mac[5]);
    ble_svc_gap_device_name_set(name);
    ride_state_update(set_name_fn, name);
    ble_att_set_preferred_mtu(517);
    map_worker_start();

    nimble_port_freertos_init(host_task);
}

// ---------- devlink（components/devlink，docs/devlink.md 第 1 节）----------
// 下面几个任何任务都能调：NimBLE 的通知、MTU、RSSI 接口自己拿主机锁

bool ble_phone_bin(const uint8_t *p, size_t n)
{
    if (s_phone == NONE || !s_tx_sub) return false;
    struct os_mbuf *om = ble_hs_mbuf_from_flat(p, n);
    // 失败时 om 由 NimBLE 释放。不记进 s_ntf_fail：devlink 发满了会自己退避重发，别冲淡 MotoNav 通知的失败计数
    return om && ble_gatts_notify_custom(s_phone, s_tx_handle, om) == 0;
}

int ble_phone_mtu(void)
{
    uint16_t c = s_phone;
    if (c == NONE || !s_tx_sub) return 0;
    return ble_att_mtu(c);
}

bool ble_phone_rssi(int *rssi)
{
    uint16_t c = s_phone;
    int8_t r;
    if (c == NONE || ble_gap_conn_rssi(c, &r) != 0) return false;
    *rssi = r;
    return true;
}

int64_t ble_phone_bulk_ms(void) { return __atomic_load_n(&s_dl_bulk_ms, __ATOMIC_RELAXED); }
