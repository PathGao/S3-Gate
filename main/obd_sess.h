#pragma once
// ELM327 会话状态机：连上适配器之后的初始化、轮询、熄火判断。纯 C，时间由调用方给，主机上测：test/test_obd.c。
// 发命令走回调；收到的每一帧（'>' 之前的文本）喂 obd_sess_frame；每 ~25 ms 调一次 obd_sess_tick。
// 指令序列和周期照 docs/obd-adapter.md 7.2–7.5，和它不同的地方写在 docs/operation-logic.md 第 11 节。
#include <stdbool.h>
#include <stdint.h>
#include "elm.h"

typedef enum {
    OBD_PH_IDLE,    // 没连适配器
    OBD_PH_INIT,    // 初始化中
    OBD_PH_LIVE,    // 车在回答，轮询中
    OBD_PH_NOECU,   // 适配器在，车上电脑不回答（点火关闭）；每 5 秒探一次
} obd_phase_t;

// 读到的值。has_* = false 时值无意义
typedef struct {
    bool has_rpm;     int rpm;
    bool has_kmh;     int kmh;
    bool has_cool;    int cool_c;
    bool has_iat;     int iat_c;
    bool has_fuel;    int fuel_pct;
    bool has_volt;    float volt;      // ATRV（适配器量的 OBD 口电压），不支持时 0142
    bool has_thr;     int thr_pct;
    bool has_amb;     int amb_c;
    bool has_odo;     float odo_km;    // A6 总里程
    bool has_load;    int load_pct;    // 04 发动机负荷
    bool has_maf;     float maf_gps;   // 10 进气流量 g/s（算油耗）
    uint8_t fuel_type;                  // 0151 原值，0 = 没读到
    int8_t rpm_pid;                     // 1 车支持 0C，-1 车不支持或一直不回，0 还不知道
    char gear;                          // A4 换出的 '1'..'9'，0 = 没有
    int64_t kmh_ms;                     // 车速读到的时间（给车速仲裁判过期）
} obd_vals_t;

// 轮询任务
enum {
    OT_FAST,    // 010C0D（CAN）或 010C（非 CAN）
    OT_SPD,     // 010D：非 CAN 车单独问
    OT_THR,     // 0111
    OT_GEAR,    // 01A4
    OT_COOL,    // 0105
    OT_IAT,     // 010F
    OT_VOLT,    // ATRV，不支持时 0142
    OT_FUEL,    // 012F
    OT_AMB,     // 0146
    OT_FTYPE,   // 0151，读到一次就停
    OT_ODO,     // 01A6 总里程
    OT_LOAD,    // 0104 发动机负荷，快组
    OT_MAF,     // 0110 进气流量，每秒（油耗）
    OT_N,
};

typedef struct {
    bool on;
    uint16_t period_ms;
    int64_t due;
    int64_t ok_ms;     // 最近一次读到
    uint8_t nodata;    // NO DATA 次数（只数两次之间别的 PID 答过的，熄火时的 NO DATA 不算）
    int64_t nd_ms;     // 上一次 NO DATA 的时间
} obd_task_t;

typedef struct obd_sess {
    // 调用方填
    void (*send)(const char *cmd, void *ctx);
    void *ctx;
    uint8_t saved_proto;      // NVS 里存的协议号，0 = 没有
    uint32_t drop_after_ms;   // 熄火多久后看电压决定断不断，0 = OBD_DROP_AFTER_MS。熄火断开后再连上时调用方给短的

    // 调用方读
    obd_phase_t phase;
    obd_vals_t v;
    uint32_t vseq;            // 值变了加 1
    bool adapter_ok;          // 答过 ATI（确认是 ELM 适配器）：调用方据此记住地址
    uint8_t proto;            // ATDPN 读到的，非 0 且和 saved_proto 不同时调用方存 NVS
    bool want_drop;           // 熄火够久、电压也低：请调用方断开蓝牙（让适配器睡）
    bool flush_rx;            // 超时了：请调用方清掉收包缓冲（调用方清完置 false）
    bool want_reconnect;      // 初始化 60 秒没走完（适配器卡住）：请调用方断开，按普通退避重连

    // 内部
    int step;                 // 初始化第几步
    char cmd[24];
    bool inflight;
    int kind;                 // 在路上的是哪一类请求（见 obd_sess.c）
    int task;                 // LIVE 时在路上的任务
    int64_t sent_ms, tmo_ms;
    uint8_t retry;
    uint32_t bm[ELM_BM_N];
    bool bm_ok;
    bool locked;              // 已 ATSH + ATCRA 只问发动机电脑
    bool atrv_ok;
    bool split;               // 车不接受 010C0D 合并：转速、车速分开问
    bool tables_done;         // 支持表读完了（熄火后恢复时据此决定补初始化还是直接轮询）
    uint8_t merge_bad;        // 合并请求连续没拿全
    int64_t init_ms;
    uint8_t fail_run;         // 连续失败（超时、NO DATA、出错）
    uint8_t tmo_run;          // 连续超时
    uint8_t garble_run;
    int64_t ecu_ms;           // 车上电脑最近一次回答
    int64_t noecu_ms;         // 进 NOECU 的时间
    int64_t next_ms;          // NOECU 下次探测
    obd_task_t t[OT_N];
} obd_sess_t;

void obd_sess_start(obd_sess_t *s, int64_t now);   // 蓝牙通了、通知打开了
void obd_sess_stop(obd_sess_t *s);                 // 蓝牙断了：清值，回 IDLE
void obd_sess_frame(obd_sess_t *s, const char *txt, int64_t now);
void obd_sess_tick(obd_sess_t *s, int64_t now);
// 值过期：LIVE 里某项超过 max(3 s, 3 个周期) 没更新就算没有。写 ride_state 前调
void obd_sess_vals(const obd_sess_t *s, int64_t now, obd_vals_t *out);

// 调参（docs/obd-adapter.md 7.4、7.5，要在真车上再调）
#define OBD_TMO_AT_MS 4000
#define OBD_TMO_SEARCH_MS 25000     // 第一次 0100，协议全自动搜索
#define OBD_TMO_SEARCH_SAVED_MS 12000
#define OBD_TMO_TABLE_MS 3000
#define OBD_TMO_POLL_MS 1200
#define OBD_OFF_FAILS 6             // 连续失败这么多次……
#define OBD_OFF_QUIET_MS 3000       // ……且这么久没有新值，算熄火
#define OBD_PROBE_MS 5000           // 熄火后探测间隔
#define OBD_DROP_AFTER_MS 180000    // 熄火 3 分钟后看电压决定断不断
#define OBD_DROP_VOLT 13.0f         // 低于它说明发电机没转
