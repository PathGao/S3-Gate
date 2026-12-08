#pragma once
// MotoNav 协议解析（docs/motonav-protocol.md）。纯 C，不依赖 ESP-IDF，主机上测：test/test_motonav.c。
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "mapfc.h"

// ---- 消息里带的数据块（ride_state 也直接用这些结构存）----

#define MN_LANES_MAX 8
typedef struct {            // #j：每车道 背景方向码、推荐方向码（0xF = 不推荐）
    uint8_t n;
    uint8_t bg[MN_LANES_MAX], fr[MN_LANES_MAX];
} mn_lanes_t;

#define MN_TRAF_MAX 40
typedef struct {            // #u：不畅通路段，离路线起点的米数区间 [a, b)，状态 2 缓行 3 拥堵 4 严重
    uint8_t n;
    struct { int32_t a, b; uint8_t st; } seg[MN_TRAF_MAX];
} mn_traf_t;

#define MN_CAMS_MAX 10
typedef struct {            // #c：电子眼 / 道路安全提示，x y 是小地图平面坐标（米）
    uint8_t n;
    int frame;              // 坐标系编号，只和 #p 的比相等
    struct { int32_t x, y; int16_t limit; uint8_t icon; } cam[MN_CAMS_MAX];
} mn_cams_t;

#define MN_WX_FC_MAX 6
typedef struct {            // #W：天气主页
    uint8_t icon;           // 0 晴 1 多云 2 阴 3 雨 4 大雨 5 雷 6 雪 7 雾霾 8 雨夹雪 9 沙尘 10 晴夜 11 多云夜
    int8_t temp;
    char time[8];           // 更新时间 "HH:MM"
    bool hourly;            // true 逐小时（最多 6 组），false 按天（最多 4 组）
    uint8_t n;
    // 逐小时：时、图标、温度、降水概率；按天：星期(1=周一)、图标、最高、最低
    int16_t f[MN_WX_FC_MAX][4];
} mn_weather_t;

#define MN_RAIN_MAX 24
typedef struct {            // #WX：降雨、空气、预警
    int16_t aqi;            // -1 无数据
    int16_t alerts;         // 预警条数
    int16_t level;          // 预警级别，>=3 标题变橙
    uint32_t alert_tag;     // 预警标题哈希，变了说明是新预警
    uint8_t rain_n;
    int16_t rain[MN_RAIN_MAX];  // 0.01 mm/5 分钟，-1 无数据
} mn_wx_t;

typedef enum {
    MN_IGNORE,    // 不认识或不需要的消息，含心跳 P
    MN_NAV,       // 方向,距离[,角度]
    MN_SPEED,     // #v,车速
    MN_POS,       // #p,坐标系,x分米,y分米,朝向,车速（车速也在 speed_kmh）
    MN_CLEAR,     // C：退出导航回待机
    MN_LIMIT,     // #k,限速,距离 / #k（limit=0 收起）
    MN_LANES,     // #j,编码 / #j
    MN_TRIP,      // #e,剩余米,到达HHMM,红绿灯数；格式不对 = 收起行程信息（trip_ok=false）
    MN_LIGHT,     // #g,米 / #g（light_m=-1 收起）
    MN_REROUTE,   // #y,1/0
    MN_FASTER,    // #h,分钟 / #h（faster_min=-1 收起）
    MN_GPS_WEAK,  // #x,1/0
    MN_TRAFFIC,   // #u,起,止,状态,... / #u
    MN_CAMS,      // #c,坐标系,x,y,限速,图标,... / #c
    MN_STATS,     // #O米/分钟/最高车速（无逗号）
    MN_PROG,      // #M1 / #M0 行程进度环开关
    MN_WEATHER,   // #W,...
    MN_WX,        // #WX,...
    MN_WX_RESET,  // #WXRESET
    MN_MUSIC,     // #Z,有会话,播放中,按钮掩码
    MN_MUSIC_ACK, // #ZACK,n
    MN_CALL,      // #i,1,号码 / #i,0
    MN_NIGHT,     // #n,1 / #n,0 夜间配色（on）
    MN_BRIGHT,    // #b,N 亮度 5–255（bright，已夹紧）
    MN_WAYPOINT,  // #J 到达途经点（无逗号）
    MN_CLEAN,     // #w,1 / #w,0 清爽模式（on）
    MN_CURVE,     // #Q,1 / #Q,0 弯道急缓上色（on）
    MN_CRUISE,    // #z,1 / #z,0 巡航模式（on）
    MN_GHOST_OFF, // #o 不显示原路线（清掉 'M' type 4）
} mn_kind_t;

typedef struct {
    mn_kind_t kind;
    // MN_NAV。dir 是单个字符：L R U S A 原样，SL 记 'l'，SR 记 'r'。
    char dir;
    int dist_m;
    bool has_angle;  // 只在角度符号和方向一致时为真，已夹到 ±150°；U 带非零角度时为真，记成 ±180（正 = 右掉头）
    int angle;
    // MN_SPEED / MN_POS
    int speed_kmh;
    // MN_POS
    int frame, x_dm, y_dm, hdg;
    // MN_LIMIT
    int limit, limit_dist;
    // MN_TRIP
    bool trip_ok;
    int remain_m, eta_hhmm, lights;
    // MN_LIGHT
    int light_m;
    // MN_REROUTE / MN_GPS_WEAK / MN_PROG / MN_CALL（来电开始）/ MN_NIGHT（夜间）/ MN_CLEAN / MN_CURVE / MN_CRUISE
    bool on;
    // MN_BRIGHT
    int bright;
    // MN_FASTER
    int faster_min;
    // MN_STATS：max_kmh 可缺省（-1）
    int stat_m, stat_min, stat_max_kmh;
    // MN_MUSIC
    bool music_have, music_playing;
    uint8_t music_actions;
    // MN_MUSIC_ACK
    int ack;
    // MN_CALL：号码截到 16 字符
    char call_num[17];
    mn_lanes_t lanes;
    mn_traf_t traf;
    mn_cams_t cams;
    mn_weather_t weather;
    mn_wx_t wx;
} mn_msg_t;

// 一条文字消息（一个 ATT 写入）。不要求以 0 结尾，函数自己去首尾空白。
void motonav_parse_text(const uint8_t *p, size_t n, mn_msg_t *out);

// ---- 'M' 大块数据：按位图记收到哪些片，收齐就该回 K,类型,编号 ----
// 类型 2 路线、3 底图、4 原路线（G16）要存内容（mn_bulk_t 设了 alloc 时）：第一片到时按 total 申请一块，按 offset 拷进去；
// 收齐后调用方 motonav_bulk_take 拿走去解析，解析不过 motonav_bulk_drop 清掉（不回 K，App 8 秒后重发）。
// 类型 5 全彩帧同样存内容（mapfc.h）。类型 1 和没设 alloc 时只记位图。
// 类型 > 5 丢弃、不回 K（MotoNav 固件只认 1–4，S3 旧固件只认 1–4，都丢 type 5；手机看能力位 14 才发）。
#define MN_BULK_TYPES 5
#define MN_BULK_MAX_PARTS 4096
#define MN_ROUTE_MAX_BYTES 98304     // type 2 缓冲上限（协议 2.15：96 KB）
#define MN_RASTER_MAX_BYTES 512000   // type 3 缓冲上限（500 KB）
typedef struct {
    uint8_t id;
    uint16_t parts;
    uint32_t total;
    uint16_t got;
    uint8_t done;            // 0 收着，1 收齐还没取走，2 取走了（之后的重复片只再回 K）
    uint8_t *data;           // 整份内容，只有要存的类型才有
    uint8_t bits[MN_BULK_MAX_PARTS / 8];
} mn_bulk_slot_t;

typedef struct {
    mn_bulk_slot_t slot[MN_BULK_TYPES];  // 下标 = 类型 - 1
    void *(*alloc)(size_t n);            // NULL = 不存内容
    void (*free)(void *p);
} mn_bulk_t;

// 清掉所有类型（释放存着的内容），alloc / free 保留
void motonav_bulk_reset(mn_bulk_t *b);
// 喂一个以 'M' 开头的包。返回 true 表示这份已收齐（含收齐后又收到重复片），
// 应回通知 "K,*type,*id"（要存的类型先 take 解析，解析过了才回）。
bool motonav_bulk_feed(mn_bulk_t *b, const uint8_t *p, size_t n, uint8_t *type, uint8_t *id);
// 刚收齐、还没取走的内容：所有权交给调用方（用 b->free 释放），*len = total。没有返回 NULL
uint8_t *motonav_bulk_take(mn_bulk_t *b, uint8_t type, size_t *len);
// 解析不过：这一类型从头收（同编号重发也会重新收）
void motonav_bulk_drop(mn_bulk_t *b, uint8_t type);

// ---- type 3 底图（协议 2.15）：头 16 字节 + RLE ----
#define MN_RASTER_MAX_PX 1300
typedef struct {
    uint16_t frame;          // 坐标系编号，和 #p 的比相等
    int32_t x0, y0;          // 左上角（米），第 0 行最北，行向南增长
    uint16_t w, h;
    uint16_t mpp_mm;         // 每像素毫米
    bool bld;                // flags bit14：带楼块（颜色 4–7，这里并进街区）
    const uint8_t *rle;      // 像素流（指向载荷里）
    size_t rle_n;
} mn_raster_t;
// 只读头。不认：长度不够、宽高 0 或超 1300、每像素毫米 0、带调色板（bit15，卫星图，S3-Gate 的 App 不发）
bool motonav_raster_head(const uint8_t *p, size_t n, mn_raster_t *r);
// 解 RLE 成 2 位图（0 街区 1 道路 2 绿地 3 水面），同时校验：颜色越界、行程溢出、像素数 ≠ w×h 都返回 false。
// out 至少 motonav_raster_bytes(r) 字节；NULL 只校验
bool motonav_raster_decode(const mn_raster_t *r, uint8_t *out);
static inline int motonav_raster_stride(int w) { return (w + 3) / 4; }
static inline size_t motonav_raster_bytes(const mn_raster_t *r) { return (size_t)motonav_raster_stride(r->w) * r->h; }
// 2 位图按 16×16 像素分块存（A3，道理同 mapfc.h 的全彩帧）：每字节 4 个像素（x&3 = 0 在最低两位），
// 一块 = 16 行 × 4 字节。字节数和按行存一样（每行 stride 字节，不补边）：先按 16 行一条带，带里按 4 字节一块，
// 块里按行；最右一块宽 stride%4 字节、最下一条带高 h%16（除不尽时）。返回第 x 列第 y 行所在的字节
static inline size_t motonav_raster_off(int w, int h, int x, int y)
{
    int stride = motonav_raster_stride(w), b = x >> 2;
    int bb = b & ~3, yb = y & ~15;
    int tw = stride - bb < 4 ? stride - bb : 4;   // 这一块几个字节宽
    int bh = h - yb < 16 ? h - yb : 16;           // 这条带几行高
    return (size_t)yb * stride + (size_t)bb * bh + (size_t)(y & 15) * tw + (b & 3);
}
static inline uint8_t motonav_raster_px(const uint8_t *d, int w, int h, int x, int y)
{
    return (d[motonav_raster_off(w, h, x, y)] >> ((x & 3) * 2)) & 3;
}

// ---- type 2 路线（协议 2.15）：起点 + 相对位移 [+ 红绿灯] ----
#define MN_ROUTE_MAX_PTS 24000
#define MN_GHOST_MAX_PTS 6000                                // type 4 原路线点数上限（协议 2.15 GHOST_MAX）
#define MN_GHOST_MAX_BYTES (12 + 4 * MN_GHOST_MAX_PTS + 64)  // type 4 收包缓冲上限
#define MN_ROUTE_LIGHT_MAX 600
typedef struct {
    uint16_t frame;
    int32_t x0, y0;          // 起点（米）
    uint16_t n;              // 点数 ≥ 1
    const uint8_t *d;        // (n-1) × {i16 dx, i16 dy}，米，相对上一点
    uint16_t lights;         // 红绿灯数
    const uint8_t *ld;       // lights × {i32 x, i32 y, u16 段号, u8 段内比例}
    const uint8_t *curv;     // 每个点的弯急程度 MN_CURV_*（G8，motonav_map_build 算好跟路线放一起）；NULL = 没算
} mn_route_t;
// 长度对不上、点数 0 或超上限、红绿灯数超上限返回 false
bool motonav_route_parse(const uint8_t *p, size_t n, mn_route_t *r);
// ---- 弯道急缓（G8，#Q）：每个点往回 MN_CURV_HALF_M 米、往前 MN_CURV_HALF_M 米各连一条弦，两条弦的方向差 ----
// 圆弧上方向差 ≈ 25/R 弧度：≥ 35° ≈ 半径 40 米以内（急弯），≥ 15° ≈ 半径 95 米以内（中弯）；路口直角弯是 90°。
// 离路线头尾不到 3 米的一边当直的。阈值是按半径自己定的，没实测（docs/operation-logic.md 10.13）
#define MN_CURV_HALF_M 25.0f
#define MN_CURV_MID_DEG 15.0f
#define MN_CURV_SHARP_DEG 35.0f
enum { MN_CURV_EASY, MN_CURV_MID, MN_CURV_SHARP };
// out 至少 r->n 字节。O(n)，不申请内存
void motonav_route_curv(const mn_route_t *r, uint8_t *out);
// 一段（第 s 点到第 s+1 点）的弯急：两头取急的
static inline uint8_t motonav_route_seg_curv(const mn_route_t *r, int s)
{
    if (!r->curv) return MN_CURV_EASY;
    uint8_t a = r->curv[s], b = r->curv[s + 1 < r->n ? s + 1 : s];
    return a > b ? a : b;
}

// 第 i 个点之后的位移（i 从 1 起）
static inline void motonav_route_step(const mn_route_t *r, int i, int32_t *x, int32_t *y)
{
    const uint8_t *q = r->d + (size_t)(i - 1) * 4;
    *x += (int16_t)(q[0] | q[1] << 8);
    *y += (int16_t)(q[2] | q[3] << 8);
}

// ---- 地图（解好的底图 + 路线）：ride_state.c 加锁存一份，预览 preview.c 不加锁存一份 ----
typedef struct {
    bool have;               // 有底图
    mn_raster_t r;           // 头（r.rle 无效）
    uint8_t *px;             // 2 位图，motonav_raster_bytes 字节，分块存（motonav_raster_off）
    bool have_route;
    mn_route_t route;        // 指针指向 route_buf（route.curv 也在这块里）
    uint8_t *route_buf;
    // 'M' type 4 原路线（G16，导入的分享路线）：格式同 type 2，不带红绿灯；地图表盘画成淡色细线。#o、C 清掉
    bool have_ghost;
    mn_route_t ghost;        // 指针指向 ghost_buf
    uint8_t *ghost_buf;
    uint8_t seq;             // 换一次底图、路线或全彩帧加 1
    // type 5 全彩帧（ride_state.c / preview.c 自己存，motonav_map_* 不管它）：现在这帧、上一帧（A8，只有 fmt 2 留）
    mapfc_t fc, fc_old;
    // 四色底图放掉、要回来（A4，mapfc.h）。放掉以后 have 还是真、r 是最近一张的头，px 是 NULL：表盘画纯底色
    mapfc_hold_t hold;
} mn_map_t;
// 校验、解码一份 type 2 / 3 / 4 载荷，结果放进 *part（只填这一类的字段）。不合格或 alloc 失败返回 false，*part 不变。
// type 2 顺便算好每点弯急（route.curv）；type 4 点数后面多出来的字节不管
bool motonav_map_build(mn_map_t *part, uint8_t type, const uint8_t *p, size_t n, void *(*alloc)(size_t));
// 把 part 里 type 那一类换进 m，m 原来的那一类换到 part 里（调用方之后 motonav_map_free 掉 part）
void motonav_map_swap(mn_map_t *m, mn_map_t *part, uint8_t type);
void motonav_map_free(mn_map_t *m, void (*fr)(void *));

// ---- 'B' 文字图片：手机把中文渲染成 4 位灰度位图分片发来 ----
// 栏：0 路名 1 底部信息 2 来电人 3 天气地名 4 风湿度 5 歌名 6 歌手 7 降雨 8 空气 9-11 预警标题/正文/建议
// 12 通知标题 13 通知正文 14-15 保留（S3 扩展，docs/phone-app-design.md 6.3；原版 App 只发 0-11）
#define MN_IMG_SLOTS 16
#define MN_IMG_MAX 16384     // 一张图最多字节数（协议 6.R6 建议放宽到 16 KB）
#define MN_IMG_MAX_PARTS 32
typedef struct {
    uint8_t *show, *recv;    // 各 MN_IMG_MAX 字节，调用方分配（固件放 PSRAM）
    uint16_t w;              // 显示中的图宽，0 = 这一栏空
    uint8_t h;
    int recv_id;             // 正在收的图编号，-1 = 没在收
    uint16_t rw;
    uint8_t rh, rparts;
    uint32_t rmask;          // 收到了哪些片
} mn_img_t;

// 像素格式：每行 (w+1)/2 字节，偶数列在高 4 位。
static inline size_t motonav_img_bytes(int w, int h) { return (size_t)((w + 1) / 2) * h; }
static inline uint8_t motonav_img_px(const uint8_t *d, int w, int x, int y)
{
    uint8_t b = d[y * ((w + 1) / 2) + (x >> 1)];
    return (x & 1) ? (b & 0x0F) : (b >> 4);
}
// 清空所有栏（不释放缓冲）
void motonav_img_reset(mn_img_t imgs[MN_IMG_SLOTS]);
void motonav_img_clear(mn_img_t *im);
// 喂一个以 'B' 开头的包。这一栏收齐换图或被清空时返回栏号，否则 -1。
int motonav_img_feed(mn_img_t imgs[MN_IMG_SLOTS], const uint8_t *p, size_t n);

// ---- 行程进度（#e）：剩余里程变少就算走掉了，一次少太多当重新规划不算----
typedef struct {
    int32_t done_m;      // 累计已走
    int32_t last_rm;     // 上次剩余，-1 = 还没收到
    int64_t last_ms;
    int32_t base_m;      // 当前这条路线起点时的 done_m。#u 的米数从路线起点算，加上它才能放到行程环上
} mn_prog_t;

void motonav_prog_reset(mn_prog_t *p);
void motonav_prog_feed(mn_prog_t *p, int remain_m, int64_t now_ms);
// 已走比例 0..1000；路线太短（< 300 米）或没数据返回 -1，不显示行程环
int motonav_prog_permille(const mn_prog_t *p);
// 一段路况 [a, b)（离路线起点的米）在行程环上的位置，0..1000。只算还没走到的部分；
// 整段已走过或无效返回 false
bool motonav_traf_span(const mn_prog_t *p, int32_t a, int32_t b, int *p0, int *p1);

// ---- 电子眼：前方最近的一个 ----
// (x, y) 是当前位置（米），hdg 朝向（度，正北 0 顺时针）。只看坐标系相同、max_m 以内、
// 方位在朝向左右 60° 以内的。返回下标，没有返回 -1。
int motonav_cam_ahead(const mn_cams_t *c, int frame, float x, float y, int hdg, int max_m, int *dist_m);

// ---- 地图位置平滑（A9）：#p 约 1 Hz，直接画会每秒跳一下。地图按车速和转弯速度沿圆弧往前推，新定位到了
// 不跳过去，而是把差值在 MN_POSE_BLEND_MS 里慢慢消掉；朝向一阶跟随再限速。表盘每帧调 mn_pose_get。----
#define MN_POSE_MAX_EXTRAP_MS 1500   // 离上一个定位最多往前推这么久（定位断了，地图推到这里就停）
#define MN_POSE_LEAD_MS 300          // 再多推这么一点：定位从 GPS 到手机、蓝牙、屏幕有延迟，画面别慢半拍
#define MN_POSE_BLEND_MS 400         // 新定位和画面上的位置差多少，都在这么长时间里平滑消掉
#define MN_POSE_SNAP_M 50.0f         // 差这么多米以上不平滑，直接跳（换坐标系、重新定位、隧道出来）
#define MN_POSE_GAP_MS 3000          // 两个定位隔得比这久：不算连续行驶，这一段不外推（只平滑过去）
#define MN_POSE_MIN_MPS 0.5f         // 车速低于这个（约 2 km/h）当停着，不外推
#define MN_POSE_TURN_MAX_DPS 60.0f   // 从两个定位算出来的转弯速度上限（度/秒），防朝向跳变推出怪弧
#define MN_POSE_HDG_TAU_S 0.22f      // 朝向一阶跟随的时间常数（秒）
#define MN_POSE_HDG_RATE_DPS 70.0f   // 朝向最快每秒转这么多度：每帧最多转 70°/s × 实际帧间隔（100 ms 一帧就是 7°）
typedef struct {
    bool have;               // 有过定位
    bool live;               // 上一个定位和再上一个隔得不久：在连续行驶，可以外推
    int frame;               // 坐标系，换了就从头来
    float x, y, hdg;         // 最近一个定位（米、度）
    float v, rate;           // 车速（米/秒）、转弯速度（度/秒，顺时针正）
    int64_t t;               // 收到最近一个定位的时刻（毫秒）
    float cx, cy;            // 新定位到来时画面位置比推算位置多出来的差（米），MN_POSE_BLEND_MS 里消到 0
    float vh;                // 画面上的朝向（度，一阶跟随推算朝向）
    int64_t vt;              // 上次 mn_pose_get 的时刻，-1 = 还没取过
} mn_pose_t;
void mn_pose_reset(mn_pose_t *p);
// 新定位（now 毫秒）。kmh 是当前车速，没有或过期就传 0
void mn_pose_fix(mn_pose_t *p, int64_t now, int frame, float x, float y, float hdg, float kmh);
// 现在该画的位置和朝向（hdg 0–360）。会推进朝向的跟随，每帧调一次
void mn_pose_get(mn_pose_t *p, int64_t now, float *x, float *y, float *hdg);
// 画面接下来还会不会动（在外推、差值没消完、朝向没追上）。不动就不用一直重画
bool mn_pose_moving(const mn_pose_t *p, int64_t now);
