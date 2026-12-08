#pragma once
// S3 扩展协议（docs/phone-app-design.md 第 6 节，爬坡命令见 docs/free-climb.md 第 6 节）。
// 纯 C，不依赖 ESP-IDF，主机上测：test/test_s3ext.c。
//
// 手机 → 仪表：#S 开头（#SH #SM #SD #SP #SP? #SK #SK? #SG #SR #SU #SB #SB? #SN #SC）和 #C 开头（#CG #CS #CP #CC）。
// 原版 MotoNav App 不发这两种前缀，原命令仍全部交给 motonav_parse_text，行为不变。
// 仪表 → 手机：G, 和 D, 开头，只在本次连接收到过 #SH 之后才发（ble.c 管）。
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "ride_state.h"

#define S3_PROTO 1
// G,H 的能力位（第 6.2 节）：这一版实现了设置、表盘配色、传感器绑定、实时订阅、通知、骑行模型、爬坡、全彩地图、
// 全彩帧 4 位类别、音乐频谱、缺片回报、表盘列表、原路线、全彩帧 8 位混色（caps = 1fc0ef）
#define S3_CAP_SET    (1u << 0)
#define S3_CAP_PAL    (1u << 1)
#define S3_CAP_BIND   (1u << 2)
#define S3_CAP_SUB    (1u << 3)
#define S3_CAP_NOTE   (1u << 5)
#define S3_CAP_MODEL  (1u << 6)
#define S3_CAP_CLIMB  (1u << 7)
#define S3_CAP_MAPFC  (1u << 14)   // 全彩地图：G,MS + 'M' type 5（docs/motonav-protocol.md 2.15）
#define S3_CAP_MAPCLS (1u << 15)   // 全彩帧 fmt 2（4 位语义类别，表盘自带调色板）+ G,MR（向手机要四色底图）
#define S3_CAP_SPEC   (1u << 16)   // 音乐频谱 #SV（docs/motonav-protocol.md 2.18，main/music_spec.h）
#define S3_CAP_MISS   (1u << 17)   // 'M' 缺片回报 G,MN（docs/motonav-protocol.md 2.15，main/bulk_ack.h）
#define S3_CAP_DLIST  (1u << 18)   // 表盘列表 #SL / #SL? / G,DL（docs/phone-app-design.md 6.3，main/dials/dial_list.h）
#define S3_CAP_GHOST  (1u << 19)   // 'M' type 4 原路线 + #o（docs/motonav-protocol.md 2.15「type 4 原路线」）
#define S3_CAP_MAPMIX (1u << 20)   // 全彩帧 fmt 3（8 位混色下标 + 混色表，边缘保住抗锯齿，docs/motonav-protocol.md 2.15）
#define S3_CAPS (S3_CAP_SET | S3_CAP_PAL | S3_CAP_BIND | S3_CAP_SUB | S3_CAP_NOTE | S3_CAP_MODEL | S3_CAP_CLIMB | S3_CAP_MAPFC | \
                 S3_CAP_MAPCLS | S3_CAP_SPEC | S3_CAP_MISS | S3_CAP_DLIST | S3_CAP_GHOST | S3_CAP_MAPMIX)

// #SU 订阅位
#define S3_SUB_LR (1u << 0)
#define S3_SUB_LO (1u << 1)
#define S3_SUB_LG (1u << 2)
#define S3_SUB_LM (1u << 3)
#define S3_SUB_LB (1u << 4)

#define S3_PROFILE_MAX 48
#define S3_DL_CHUNK 32            // #SL、G,DL 一片最多几个表盘（= dial_list.h 的 DLIST_CHUNK）
#define S3_DL_MAX 128             // 一个模式的表盘列表最多几个（= DLIST_MAX）
#define S3_STALE_MS 5000          // #SG #CG #CS 超过 5 秒没更新算过期

typedef enum {
    S3_NONE,         // 不认识或格式不对：静默忽略
    S3_HELLO,        // #SH,协议版本,App 版本
    S3_MODE,         // #SM,模式
    S3_DIAL,         // #SD,模式,序号
    S3_PAL,          // #SP,模式,序号,配色
    S3_PAL_QUERY,    // #SP?（设计文档之外新加：回全部有配色表盘的 G,P，最后 G,PE）
    S3_SET,          // #SK,键,值
    S3_SET_QUERY,    // #SK?
    S3_GPS,          // #SG,海拔dm,卫星数,hdop_x10,水平精度m,累计爬升m
    S3_RESET,        // #SR,项
    S3_SUB,          // #SU,掩码
    S3_GRADE,        // #CG,坡度x10,质量
    S3_CLIMB,        // #CS,状态,剖面号,第N,共M,坡长m,均坡x10,已骑m,剩余m,剩余爬升m,剩余均坡x10,距起点m
    S3_PROFILE,      // #CP,剖面号,点数,起点距离m,间距m,首点海拔dm,差1,差2,…
    S3_CLIMB_CLEAR,  // #CC
    S3_BIND,         // #SB,类,MAC[,名字]（绑定）/ #SB,类（解绑）
    S3_BIND_QUERY,   // #SB?（设计文档之外新加：回 csc hr pwr 三条 G,B，最后 G,BE）
    S3_NOTE,         // #SN,编号 1-255,App 代码,标志（标题、正文在图片栏 12、13）
    S3_NOTE_CLEAR,   // #SN,0：收起通知
    S3_RING,         // #SC,0（不是环岛）/ #SC,旋向 1|2[,出口转角 -180..180]（导航当前一步是环岛）
    S3_DLIST,        // #SL,模式,0（恢复默认）/ #SL,模式,总数,起点,十六进制（表盘列表的一片，2 位一个注册下标）
    S3_DLIST_QUERY,  // #SL?：回三个模式的 G,DL，最后 G,DLE
    S3_NAV_ALIVE,    // #SA：导航心跳，高德还在出导航（App 每 2 秒一条）
} s3_kind_t;

// #SB 的传感器类，下标就是协议里的顺序（第 6.3 节）。这一版只连前三类
enum { S3_SB_CSC, S3_SB_HR, S3_SB_PWR, S3_SB_OBD, S3_SB_BMS, S3_SB_TPMS, S3_SB_COUNT };
#define S3_SB_LIVE 3      // csc hr pwr：仪表这一版会去连的
// G,B 的状态
enum { S3_BS_NONE, S3_BS_SEARCH, S3_BS_CONN, S3_BS_LOST };

typedef struct {
    s3_kind_t kind;
    int proto;                 // HELLO
    char app_ver[16];          // HELLO，截到 15 字符
    int mode, dial;            // MODE / DIAL / PAL
    int pal;                   // PAL
    char key[8];               // SET
    char val[64];              // SET：原样（齿比是字符串）
    int gps[5];                // GPS：海拔 dm、卫星数、hdop_x10、水平精度 m、累计爬升 m；-1 = 无值
    int item;                  // RESET
    int mask;                  // SUB
    int grade_x10, grade_q;    // GRADE
    int cs[11];                // CLIMB：按命令顺序
    int pid, n, start_m, step_m;   // PROFILE
    int32_t dm[S3_PROFILE_MAX];    // PROFILE：已经还原成绝对海拔 dm
    int sb;                    // BIND：类（S3_SB_*）
    bool has_mac;              // BIND：带 MAC = 绑定，不带 = 解绑
    uint8_t mac[6];            // BIND：按书写顺序，"AA:BB:.." 的 AA 在 mac[0]
    int note_id, note_app, note_flags;   // NOTE：编号、App 代码（0 其他 1 微信 2 QQ 3 短信 4 钉钉 5 日历）、标志（位 0 静音）
    int ring;                  // RING：0 不是环岛，1 逆时针绕（右侧通行），2 顺时针绕（左侧通行）
    bool ring_has_exit;        // RING：带出口转角
    int ring_exit;             // RING：出口相对进环方向的转角，负左正右，0 直行，±180 掉头
    int dl_total, dl_off, dl_n;    // DLIST：共几个（0 = 恢复默认）、这片从第几个起、这片几个（模式在 mode）
    uint8_t dl[S3_DL_CHUNK];       // DLIST：这片的注册下标
} s3_msg_t;

// 这条文字（去掉首尾空白后）是不是 S3 扩展命令：以 "#S" 或 "#C" 开头（大小写敏感）。
bool s3ext_is_ext(const uint8_t *p, size_t n);
// 解析一条扩展命令。不认识或格式不对时 kind = S3_NONE。
void s3ext_parse(const uint8_t *p, size_t n, s3_msg_t *out);

// 把 #SG #CG #CS #CP #CC #SM #SD #SP #SN #SC 写进状态（调用方在 ride_state_update 的锁里调）。
// #SH #SK #SK? #SP? #SR #SU 涉及连接、NVS、回包，由 ble.c 处理，这里什么也不做。
void s3ext_apply(ride_state_t *s, const s3_msg_t *m, int64_t now_ms);
// #SR,1：行程计数器清零（里程、骑行时长、最高速）
void s3ext_reset_trip(ride_state_t *s);

// 日夜：设置键 nig（0 跟手机 1 白天 2 夜间）和手机 #n 合成。返回 -1 不知道（跟手机但没收到过 #n）、0 白天、1 夜间
int s3ext_night(int cfg, bool known, bool phone);

// 通知（#SN）：收到后显示 8 秒；#SN,0 或断开收起
#define S3_NOTE_SHOW_MS 8000
#define S3_NOTE_APP_MAX 5          // 认识的 App 代码，更大的数当 0（其他）
#define S3_NOTE_MUTE 0x01          // 标志位 0：静音
bool s3ext_note_live(const ride_state_t *s, int64_t now);

// ---- 仪表 → 手机的通知（第 6.4 节）。都返回写进 buf 的长度（截断时 < 0 不发）----
typedef struct {
    const char *fw;            // 固件版本
    int mode;
    int dial[3];               // 三个模式当前表盘
    int count[3];              // 三个模式的表盘数
} s3_hello_t;
int s3ext_fmt_hello(char *buf, size_t n, const s3_hello_t *h);
// G,LR：t_ms,车速x10,来源,里程m,时长s,最高x10,踏频,心率,功率,平衡
int s3ext_fmt_lr(char *buf, size_t n, const ride_state_t *s, int64_t now_ms);
// G,LM：t_ms,W'bal J,区间,目标下限,目标上限,方向,前齿,后齿,目标踏频,估算功率
int s3ext_fmt_lm(char *buf, size_t n, const ride_state_t *s, int64_t now_ms);
// G,LG：t_ms,倾角x10,横向g x100,纵向g x100（没有倾角传感值，倾角恒 -1）
int s3ext_fmt_lg(char *buf, size_t n, const ride_state_t *s, int64_t now_ms);
// D,累计米
int s3ext_fmt_wheel(char *buf, size_t n, const ride_state_t *s);
// G,P,模式,序号,配色
int s3ext_fmt_pal(char *buf, size_t n, int mode, int dial, int pal);
// G,DL,模式,自定,总数,起点,十六进制：表盘列表 l[0..total) 从 off 起的一片（最多 S3_DL_CHUNK 个）。
// custom 0 = 默认列表（用户没定过），1 = 用户定的
int s3ext_fmt_dlist(char *buf, size_t n, int mode, bool custom, const uint8_t *l, int total, int off);

// G,MS：当前地图表盘的样式（手机照它出全彩帧，'M' type 5）。字段和 uk_map_style_t 一一对应，颜色 0xRRGGBB。
// 不是地图表盘时 ms 传 NULL，发 G,MS,0
typedef struct {
    int x, y, w, h, clip_r, car_x, car_y;
    float m_px;
    uint32_t col[4], off, route, edge, passed;
    int route_w, edge_w, passed_w;
    bool show_passed, dest;
} s3_mapstyle_t;
// 写 G,MS,<样式号>,…；*tok 返回样式号（G,MS,<号>, 之后那段文字的 16 位 FNV-1a，0 换成 1），NULL 时为 0
int s3ext_fmt_mapstyle(char *buf, size_t n, const s3_mapstyle_t *ms, uint16_t *tok);
// 视角号（全彩帧 fmt 2 的 tok）：只算决定出图视角的字段，不算颜色，换配色不变。
// 正文 "x,y,w,h,圆裁半径,车x,车y,米每像素x100,路线宽,描边宽,走过宽,标志"（同 G,MS 的写法）的 16 位 FNV-1a，0 换成 1。
// 手机照 G,MS 的这几项同样算（FullColor.gtok），两边要一字不差
uint16_t s3ext_mapstyle_gtok(const s3_mapstyle_t *ms);
// G,MR：向手机要四色底图（全彩帧回退、四色底图已经放掉时，mapfc.h 的 A4）
#define S3_MAP_REQ "G,MR"
// G,B,类,MAC,状态。mac = NULL（没绑定）时 MAC 一栏空
int s3ext_fmt_bind(char *buf, size_t n, int sb, const uint8_t *mac, int state);

// ---- 传感器绑定 ----
const char *s3ext_sb_name(int sb);          // "csc" "hr" …，越界 NULL
int s3ext_sb_find(const char *s, size_t n);  // 名字 → 类，不认识 -1
// "AA:BB:CC:DD:EE:FF"（大小写都行）→ mac[0..5]
bool s3ext_mac_parse(const char *s, size_t n, uint8_t mac[6]);
void s3ext_mac_fmt(const uint8_t mac[6], char out[18]);

// ---- 电量 V,电量,充电,USB,mV（MotoNav 原通知，协议第 3 节；不是扩展，不需要 #SH）----
// 电量 -1 = 没接电池（这时 mV 也是 -1）。电量、充电、USB 有变化或离上次 60 秒才发；mV 跟着发，单独变不算变化。
#define S3_BATT_EVERY_MS 60000
typedef struct {
    bool sent;          // 本连接发过
    int pct, chg, usb;  // 上次发的
    int64_t ms;         // 上次发的时间
} s3_batt_t;
void s3ext_batt_reset(s3_batt_t *b);   // 连上、订阅时：下一秒马上发一次
int s3ext_fmt_batt(char *buf, size_t n, const ride_state_t *s);
// 到发的时候了：写进 buf 并记下，返回长度；不用发返回 0
int s3ext_batt_due(s3_batt_t *b, const ride_state_t *s, int64_t now_ms, char *buf, size_t n);

// ---- 本连接的扩展状态：收过 #SH 才发 G, 和 D,（第 6.1 节规则 3）----
typedef struct {
    bool ext;        // 本连接收过 #SH
    uint8_t sub;     // #SU 掩码，只在 ext 时生效，断开即清
} s3_link_t;
void s3ext_link_reset(s3_link_t *l);   // 连上、断开时
// 喂一条已解析的扩展命令：#SH 置 ext 并清订阅；#SU 只在 ext 后生效
void s3ext_link_feed(s3_link_t *l, const s3_msg_t *m);
// 这条通知能不能发：G, 和 D, 开头的只在 ext 时能发，其他（U K T V…原协议）不管
bool s3ext_link_may_send(const s3_link_t *l, const char *msg);
// 每秒要发的通知：G,LR（订阅位 0）、G,LM（位 3，自行车模式）、D,（自行车模式且连着轮速传感器）。
// 没收过 #SH 时一条也没有。返回条数
#define S3_TICK_MAX 4
#define S3_MSG_LEN 112
int s3ext_tick_msgs(const s3_link_t *l, const ride_state_t *s, bool bike, int64_t now_ms, char out[][S3_MSG_LEN]);

// ---- 设置键（第 6.5 节）----
// 数值键存 int32，齿比 dt、档位比 gr 存字符串。br vol slp 的真值在 sys.c，这张表只用来校验和格式化。
typedef enum {
    S3K_BR, S3K_VOL, S3K_SLP, S3K_UN, S3K_NIG, S3K_WHL, S3K_HRM, S3K_FTP, S3K_CP, S3K_WP, S3K_FIT,
    S3K_KG, S3K_BKG, S3K_CDA, S3K_CRR, S3K_BASE, S3K_TANK, S3K_FUEL, S3K_AL_COOL, S3K_AL_VOLT, S3K_AL_RPM,
    S3K_SH_UP, S3K_SH_DN, S3K_CTMP, S3K_CTOF, S3K_L100, S3K_BRN,
    S3K_NUM_COUNT,                 // 以上数值键
    S3K_DT = S3K_NUM_COUNT,         // 齿比 "前/前:后/后/…"
    S3K_GR,                         // 档位比 "r1/r2/…"
    S3K_COUNT,
} s3_key_t;

#define S3_DT_MAX 64
typedef struct {
    int32_t v[S3K_NUM_COUNT];
    char dt[S3_DT_MAX];
    char gr[S3_DT_MAX];
} s3_cfg_t;

const char *s3cfg_name(int key);
void s3cfg_defaults(s3_cfg_t *c);
// 按名字找键，没有返回 -1
int s3cfg_find(const char *name);
// 校验并写入。返回 true = 值合法已写入；false = 不合法（c 不变）
bool s3cfg_set(s3_cfg_t *c, int key, const char *val);
// "G,K,键,值"
int s3cfg_fmt(char *buf, size_t n, const s3_cfg_t *c, int key);

// 齿比 "34/50:34/30/27/…"：牙盘排成从小到大，飞轮从大到小（model.h 的约定）。牙盘 1–3 个、飞轮 1–13 个
bool s3cfg_parse_dt(const char *dt, uint8_t *rings, uint8_t *n_front, uint8_t *cogs, uint8_t *n_rear);
