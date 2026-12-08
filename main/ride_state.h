#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "motonav.h"

// 表盘自己的大块静态变量（每个表盘一份上一帧 ride_state_t、折线点、精灵表）放 PSRAM，不占内部 RAM（2026-12-08，R2）。
// 同一时间只有一个表盘活着，几十份常驻内部 RAM 合计约 65 KB。只能在 LVGL 任务里用（写 flash 时 cache 关，中断里碰不得）
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define DIAL_BSS EXT_RAM_BSS_ATTR
#else
#define DIAL_BSS
#endif

// 各数据源（蓝牙、传感器）写，表盘读。所有字段一处存，带锁。
typedef enum { SPD_NONE, SPD_PHONE, SPD_CSC, SPD_OBD } speed_src_t;

typedef struct {
    uint32_t seq;            // 每次更新加 1，表盘据此判断要不要重画

    // 车速：多个来源时按 docs/ARCHITECTURE.md 的仲裁规则取一个
    float speed_kmh;
    speed_src_t speed_src;
    int64_t speed_ms;        // 最近一次车速更新的时间（esp_timer 毫秒），超时视为无效

    // 摩托：MotoNav 手机导航
    bool phone_connected;
    int64_t phone_msg_ms;    // 最近收到手机任何消息（含心跳）的时间；导航中 6 秒没消息显示「数据中断」
    int64_t nav_alive_ms;    // 最近一次 #SA 导航心跳（S3 App 在高德还在出导航时每 2 秒发）；0 = 这段导航还没收到过，不按它判断
    bool nav_active;
    char nav_dir;            // L/R/U/S/A 原样；SL 记 'l'，SR 记 'r'
    int nav_dist_m;
    bool nav_has_angle;
    int nav_angle;           // L/R/SL/SR：负左正右；U：180 = 右掉头（S3 扩展，原版只有左掉头）
    uint8_t nav_ring;        // #SC 环岛（S3 扩展）：0 不是环岛，1 逆时针绕（右侧通行），2 顺时针绕（左侧通行）
    bool nav_ring_has_exit;  // 知道出口方向
    int nav_ring_exit;       // 出口相对进环方向的转角：负左正右，0 直行，±180 掉头
    int64_t arrive_ms;       // 导航中方向变成 A（到达）的时间，到达页逐字打出行程统计用；0 = 没到达过

    // 摩托：导航附加元素（MotoNav 协议 2.3 节）。C 和断开时清掉
    int cam_limit;           // #k 前方测速限速 km/h，0 = 没有测速牌
    int cam_limit_dist_m;    // #k 到测速点的米数
    mn_lanes_t lanes;        // #j 车道，n = 0 不显示
    bool trip_on;            // #e 收到过有效行程信息
    int trip_remain_m;       // #e 剩余米
    int trip_eta;            // #e 到达时刻 HHMM（时*100+分）
    int trip_lights;         // #e 剩余红绿灯数
    mn_prog_t prog;          // #e 累出的已走里程，行程进度环和路况位置用
    bool prog_on;            // #M1/#M0 行程进度环开关，开机默认开
    int light_dist_m;        // #g 前方红绿灯距离，-1 = 没有
    int64_t reroute_ms;      // #y,1 开始重新规划的时间，0 = 没有；最多显示 20 秒
    int faster_min;          // #h 更快路线省几分钟
    int64_t faster_ms;       // #h 收到的时间，0 = 收起；最多显示 30 秒
    bool gps_weak;           // #x GPS 信号弱
    mn_traf_t traf;          // #u 不畅通路段（离路线起点的米数）
    mn_cams_t cams;          // #c 电子眼 / 道路安全提示的位置
    bool pos_ok;             // #p 收到过位置
    int pos_frame;           // #p 坐标系编号
    float pos_x, pos_y;      // #p 平面坐标（米）
    int pos_hdg;             // #p 朝向（度，正北 0 顺时针）
    int stat_m, stat_min, stat_max_kmh;  // #O 本次行程统计：米、分钟、最高车速（-1 没有）
    int64_t stat_ms;         // #O 收到的时间，0 = 没有
    int64_t wp_ms;           // #J 到达途经点的时间，0 = 没有（G13：3 秒短特效，main/fx.c）
    bool cruise;             // #z,1 巡航（G6）：没有目的地，地图表盘照画电子眼、限速，不画路线，底部标「巡航」。C 和断开时清掉
    // 地图显示开关（G8、G14）：手机连上时发一次、改设置时再发（协议 2.5）。断开不清，开机默认关
    bool map_clean;          // #w 清爽模式：地图照常，不画红绿灯、电子眼、安全提示、限速牌、超速红圈、行程信息
    bool map_curve;          // #Q 弯道急缓上色：前方路线按弯急涂绿 / 黄 / 红（盖过路况色）
    int phone_bri;           // #b 手机给的亮度 5–255，0 = 没收到过。只在手机连着时用（G2，main/autobri.h）

    // 摩托：天气（#W、#WX，#WXRESET 清空）。中文地名、风湿度、降雨和预警文字在图片栏 3/4/7-11
    bool wx_have;            // 收到过 #W
    int64_t wx_ms;           // #W 收到的时间；超过 15 分钟算旧，天气页会再要
    mn_weather_t wx;
    bool wx_extra;           // 收到过 #WX
    mn_wx_t wx2;

    // 摩托：音乐（#Z、#ZACK）。歌名、歌手在图片栏 5/6
    bool music_have;         // 手机上有可控的播放器
    bool music_playing;
    uint8_t music_actions;   // 按钮掩码 1 上一首 2 播放暂停 4 下一首
    int music_ack;           // 0 无，1 圆屏已发出，2 手机已收到，3 播放器已响应，4 没反应，5 没有播放器
    int64_t music_ack_ms;    // music_ack 的时间，显示 2.5 秒（1 超时变 4）

    // 音乐频谱（main/music_spec.h）：手机 #SV 或仪表麦克风写，car_waveclock、car_wave 的条条读。只有频段高度，没有声音
    uint8_t spec_src;        // 0 没收到过，1 手机，2 麦克风
    uint8_t spec_n;          // 频段数 1..32
    uint8_t spec[32];        // 各段 0..255，低频在前
    int64_t spec_ms;         // 最近一次写的时间；超过 0.5 秒算断了，条条落回平线

    // 来电（#i）。名字在图片栏 2
    bool call_on;
    char call_num[17];       // 号码，可为空
    int64_t call_ms;         // 这通来电开始的时间
    int64_t call_seen_ms;    // 最近一条 #i,1 的时间；2 分钟没新消息自动收起

    // 配对（PAIRING / LOCKED 页）。现在 ble.c 不做加密配对，始终为 0，
    // 见 docs/ARCHITECTURE.md「蓝牙」
    uint8_t pair_state;      // 0 无，1 显示配对码，2 不在允许配对的时间（LOCKED）
    uint32_t pair_code;      // 6 位配对码
    char ble_name[16];       // 本机蓝牙名 S3-Gate-XXXX，配对页底部显示

    // 文字图片（'B'）：每栏换图或清空时加 1，界面据此重新取图（ride_img_get）
    uint8_t img_seq[MN_IMG_SLOTS];
    // 地图（'M' type 3 底图、type 2 路线）：换了加 1。内容在 PSRAM，表盘画的时候 ride_map_lock 取
    uint8_t map_seq;

    // 自行车：BLE CSC 传感器
    bool csc_connected;
    float cadence_rpm;
    float trip_km;
    uint32_t ride_s;
    float max_kmh;
    // 心率带、功率计（BLE 0x180D / 0x1818，ble.c 按 #SB 绑定的 MAC 连，hr.c / pwr.c 解析）。
    // 区间每秒由 ride_zones_tick 按最大心率 / FTP 算：心率 1..5，功率 1..7，0 = 没有
    bool has_hr;
    int hr_bpm;
    uint8_t hr_zone;
    bool has_power;
    int power_w;                  // 3 秒平均
    uint8_t power_zone;
    uint8_t power_bal;            // 左腿 %，0 = 没有
    // 区间累计秒（下标 0..6 = Z1..Z7）：有功率计且填了 FTP 时按功率区间，否则有心率且填了最大心率时按心率区间；
    // 只在车速 > 1 km/h 的秒里累加，#SR,1 清零
    uint32_t zone_s[7];
    bool zone_hr;                 // zone_s 最近一秒记的是心率区间

    // 系统（sys.c 每 2 秒写）：本机电池
    bool sys_batt;           // 电池接着
    int sys_batt_pct;        // 0..100（电源芯片的电量计）
    float sys_batt_v;
    bool sys_usb;            // 插着 USB
    bool sys_charging;
    bool sys_charged;        // 插着 USB 且已充满

    // 汽车：板载加速度计（main.c 每 0.1 秒写，算法见 gforce.h）。单位 g。
    // 横向向右为正（右转弯），纵向向车头为正（加速为正、刹车为负）。
    // IMU 没初始化成功、或开机后还没停稳过一次（没有重力基准）时 has_g = false。
    bool has_g;
    float g_lat, g_lon;
    // 驾驶平顺度（smooth.h，ble.c 每秒写）：开机算新行程。行驶中（> 3 km/h）合成水平 G < 0.15 g 的秒数占比，
    // 和从第一次行驶起的分钟数。has_g 为 false 或还没行驶过时两项都是 -1
    int smooth_pct;          // 0..100
    int smooth_min;
    // 所在城市名（UTF-8，如「杭州」），空串 = 没有。car_skin 顶部胶囊用。
    // 还没有来源：要手机按定位反查城市名再发给仪表（协议字段未定），现在没人写，恒为空
    char city[24];

    // 汽车：OBD（main/obd.c 写；演示模式下 demo.c 写）
    bool obd_connected;
    int rpm;
    int coolant_c;
    float batt_v;
    bool has_fuel;           // OBD 读到了油量/电量（燃油车 PID 0x2F）
    int fuel_pct;            // 0..100
    char gear;               // 档位 'P' 'R' 'N' 'D'，手动挡 '1'–'9'；0 = 不知道。OBD PID 0xA4 只给数字档（obd.c），P R N D 标准 OBD 没有
    int range_km;            // 续航 km；-1 = 不知道。obd.c 按油量 × 油箱 ÷ 平均油耗算（main/fuel.h）
    bool has_range;          // range_km 有效：填了油箱（设置键 tank）、读到油量、不是电车
    // 车型（油车 / 电车）判断用，OBD 读取方写（obd.c；has_ev_kw 还没有来源），表盘用 ride_car_kind() 合成
    uint8_t fuel_type;       // OBD PID 0x51 燃料类型原值，0 = 没读到；8 = 纯电，其余非 0 当油车（含混动）
    int8_t rpm_pid;          // OBD PID 0x0C 转速：0 还不知道，1 车支持，-1 问了车不回（电车常见）
    bool has_ev_kw;          // 读到了电机功率。OBD 标准 PID 里没有，要车厂私有 PID
    float ev_kw;             // 电机功率 kW，负数 = 动能回收
    // OBD 客户端（main/obd.c，docs/operation-logic.md 第 11 节）写。obd_connected = obd_state 为 OBD_UI_LIVE：
    // 适配器连着且车在回答。上面 rpm、coolant_c、batt_v 只在对应 has_* 为 true 时有意义
    uint8_t obd_state;       // OBD_UI_*，菜单和表盘显示连接状态用
    bool has_rpm, has_coolant, has_batt_v;
    bool has_throttle;       // PID 0x11
    int throttle_pct;
    bool has_intake;         // PID 0x0F 进气温度
    int intake_c;
    bool has_ambient;        // PID 0x46 车外温度
    int ambient_c;
    bool obd_kmh_ok;         // PID 0x0D 车速，交给 ble.c 的车速仲裁（OBD 排在轮速传感器后、手机前）
    float obd_kmh;
    int64_t obd_kmh_ms;
    bool has_load;           // PID 0x04 发动机负荷（C23 橙针用它近似功率）
    int load_pct;
    bool has_odo;            // PID 0xA6 总里程（车支持才有，每 60 秒读一次）
    float odo_km;            // km，分辨率 0.1
    bool has_ev_mode;        // 读到了电车驾驶模式（车厂私有数据，还没有来源）
    char ev_mode[12];        // 驾驶模式名（UTF-8，如 ECO），表盘原样显示

    // ===== S3 扩展（docs/phone-app-design.md 第 6 节，解析在 s3ext.c）=====
    // 界面现在的模式和表盘（app.c 每次换页写）；手机 #SM / #SD 的请求，app.c 下一帧应用后清成 -1
    int8_t ui_mode, ui_dial;
    int8_t req_mode;              // -1 没有
    int8_t req_dial_mode, req_dial;  // req_dial -1 没有
    int8_t req_pal_mode, req_pal_dial, req_pal;  // #SP：req_pal -1 没有

    // 手机 GPS（#SG），gps_ms 超过 5 秒算过期。无值的项：alt_ok false、其余 -1
    int64_t gps_ms;
    bool alt_ok;
    float alt_m;
    int gps_sats;
    float hdop;                   // -1 没有
    int gps_acc_m;                // 水平精度
    int asc_m;                    // 累计爬升（手机算，从上次 #SR,1 起）

    // 坡度（#CG）。grade_q 0 没有 1 粗略（只有 GPS）2 好；grade_ms 超过 5 秒算过期
    int16_t grade_x10;
    uint8_t grade_q;
    int64_t grade_ms;

    // 爬坡（#CS），字段照 docs/free-climb.md 第 6 节。不知道的数 -1。climb_ms 超过 5 秒读数显示 --
    uint8_t climb_state;          // 0 无 1 前方有坡 2 坡上 3 登顶
    int16_t climb_pid;            // 剖面号，和 profile_id 相同才画剖面
    int16_t climb_idx, climb_cnt;
    int32_t climb_len_m;
    int16_t climb_avg_x10;
    int32_t climb_done_m;         // 已骑：手机给的值 + 之后的轮速增量（climb_view.c）
    int32_t climb_left_m;         // 剩余：手机给的值 − 之后的轮速增量，不小于 0
    int32_t climb_asc_left_m;
    int16_t climb_left_avg_x10;
    int32_t climb_to_start_m;     // 距起点
    int64_t climb_ms;
    int32_t climb_cs_done_m, climb_cs_left_m;  // 最近一条 #CS 原值
    float climb_cs_wheel_m;       // 收到那条 #CS 时的 wheel_m，-1 = 当时没有轮速传感器

    // 剖面（#CP）：等距海拔，绝对值 dm。profile_n = 0 没有
    int16_t profile_id;
    uint8_t profile_n;
    int32_t profile_start_m;      // 第一个点在坡段上的距离（放大窗时不为 0）
    int16_t profile_step_m;
    int32_t profile_dm[48];
    float grade_ahead;            // 当前位置往前 200 m 的平均坡度 %，NaN = 不知道（climb_view.c）

    // 轮速传感器累计里程（开机起，不清零），D, 回传和爬坡推进用
    float wheel_m;

    // 骑行模型（ride_model.c 每秒写，model.c 的 model_out_t）
    bool model_on;                // 自行车模式且在算
    float wbal_j;                 // NaN = 没有（没功率计或没 CP/W'）
    uint8_t zone;                 // 功率区间 1..7，0 = 没有；pwr_est 时由估算功率算
    float tgt_lo_w, tgt_hi_w;     // 目标功率带，NaN = 没有
    uint8_t shift_dir;            // 0 无 1 换重 2 换轻（正在显示的建议）
    uint8_t gear_f, gear_r;       // 当前档位齿数（推算），0 = 不知道
    uint8_t shift_f, shift_r;     // 建议换到的档位齿数，0 = 不知道（没有齿比时只给方向）
    uint16_t tgt_cad;             // 换挡后的踏频，0 = 不知道
    bool pwr_est;                 // 没有功率计，power_est_w 是估算值（界面标「估」）
    float power_est_w;            // NaN = 没有
    // 显示要的参数（设置键原值，表盘不读 s3_cfg）：W'bal 百分比 = wbal_j / wp_j；bike_graph 按 ftp_w 把目标带画到区间条上
    uint32_t wp_j;                // W'（#SK,wp），0 = 没有
    uint16_t ftp_w;               // 区间用的 FTP（没填用 CP），0 = 没有

    // 日夜（#n 原命令 + 设置键 nig，docs/phone-app-design.md C13）
    bool night_known;      // 收到过手机 #n（断开不清，日出日落不会因为断开变）
    bool night_phone;      // 手机最近一条 #n
    uint8_t night_cfg;     // 设置键 nig：0 跟手机 1 白天 2 夜间（s3link 开机和改设置时写）
    // 通知（#SN，第 6.3 节）。标题、正文在图片栏 12、13
    bool note_on;
    uint8_t note_id, note_app, note_flags;   // 编号 1–255；App 代码 0 其他 1 微信 2 QQ 3 短信 4 钉钉 5 日历（别的数当 0）；标志位 0 静音
    int64_t note_ms;       // 收到的时间

    // 板上传感器（docs/data-sources.md N07、N21、N23）。没有值时 has_* = false
    // 车内温度：估算值 = QMI8658 片上温度 − 设置键 ctof（main.c 的 IMU 任务每秒写，onboard.h）。
    // 设置键 ctmp = 1（车外温度，要 OBD）或 IMU 没起来时 false
    bool has_cabin;
    int cabin_c;
    // 设置键 ctmp = 1（main.c 的 IMU 任务写）：「车内温度」那格改用 OBD 车外温度（has_ambient / ambient_c），
    // 这时 has_cabin 为 false。表盘用 ride_cabin_c() 取，不直接读 has_cabin
    bool cabin_ambient;
    // 倾角（摩托）：陀螺仪 + 加速度计互补滤波（lean.h），右倾为正，度。还没定出装车方向时 false
    bool has_lean;
    float lean_deg;
    // CPU 占用：FreeRTOS 运行时统计，两核平均（sys.c 每 2 秒写；sdkconfig 没开运行时统计时一直 false）
    bool has_cpu;
    uint8_t cpu_pct;
} ride_state_t;

// OBD 连接状态（ride_state_t.obd_state）
enum {
    OBD_UI_OFF,         // 不在汽车模式，或固件开了演示数据
    OBD_UI_SEARCH,      // 搜索中
    OBD_UI_NOT_FOUND,   // 扫了 20 秒没找到接头，退避后再扫
    OBD_UI_CONNECTING,  // 连接、初始化中
    OBD_UI_LIVE,        // 实时
    OBD_UI_NO_ECU,      // 接头在，车没回应（点火关闭）
};

// 车型：表盘按它切换「油车千转 / 电车功率」。prev 是上一次的结果（表盘自己记），判断不出时沿用。
// 依据按先后：没接 OBD → 不知道；PID 0x51 = 8 → 电车，其他非 0 → 油车；读到电机功率 → 电车；
// 转速 > 0 → 油车；车不回转速 PID → 电车；都不满足（比如油车熄火、转速 0）→ 沿用 prev。
enum { CAR_KIND_NONE, CAR_KIND_ICE, CAR_KIND_EV };
static inline int ride_car_kind(const ride_state_t *s, int prev)
{
    if (!s->obd_connected) return CAR_KIND_NONE;
    if (s->fuel_type == 8) return CAR_KIND_EV;
    if (s->fuel_type) return CAR_KIND_ICE;
    if (s->has_ev_kw) return CAR_KIND_EV;
    if (s->rpm > 0) return CAR_KIND_ICE;
    if (s->rpm_pid < 0) return CAR_KIND_EV;
    return prev;
}

// 表盘「车内温度」那格的值：设置键 ctmp = 0 用板上估算（has_cabin / cabin_c），ctmp = 1 用 OBD 车外温度
// （PID 0x46，OBD 实时且车回了这一项才有）。没有返回 false，表盘显示「--」。
static inline bool ride_cabin_c(const ride_state_t *s, int *c)
{
    if (s->cabin_ambient) {
        if (!s->obd_connected || !s->has_ambient) return false;
        *c = s->ambient_c;
        return true;
    }
    if (!s->has_cabin) return false;
    *c = s->cabin_c;
    return true;
}

// app_main 里在启动任何读写任务前调用一次。
void ride_state_init(void);
void ride_state_get(ride_state_t *out);
// 在锁内调用 fn 修改状态，结束后 seq 自动加 1。
void ride_state_update(void (*fn)(ride_state_t *s, void *ctx), void *ctx);

// 文字图片（'B'）。位图本身太大不放进 ride_state，存在 PSRAM，同一把锁保护。
// 文字图片缓冲现在占的 PSRAM 字节（按需申请，内存日志用）
size_t ride_img_bytes(void);
// 喂一个 'B' 包；收齐或清空时对应栏的 img_seq 加 1。
void ride_img_feed(const uint8_t *p, size_t n);
// 清空栏 [from, to]（C、断开时清路名、底部信息、来电人 0–2）
void ride_img_clear(int from, int to);
// 把一栏拷出来：4 位灰度，每行 (w+1)/2 字节。dst 至少 MN_IMG_MAX 字节。空栏返回 false。
bool ride_img_get(int slot, uint8_t *dst, uint16_t *w, uint8_t *h);

// 地图（'M' type 2 路线、3 底图、4 原路线，docs/motonav-protocol.md 2.15）。解好的存在 PSRAM，自己一把锁。
// 喂一份收齐的载荷：校验、解码，合格才替换旧的并让 map_seq 加 1，返回 true（调用方这时才回 K）。
// 在蓝牙任务里调，解 600×600 的底图约几毫秒到十几毫秒（docs/operation-logic.md 地图一节）
bool ride_map_feed(uint8_t type, const uint8_t *p, size_t n);
// 表盘画地图时拿着锁读，画完马上 unlock。返回的指针只在锁内有效
const mn_map_t *ride_map_lock(void);
void ride_map_unlock(void);
// 地图表盘每次判断完画法调一次（锁外）：fc_ok 现在画全彩帧，cls 那帧是 fmt 2，drop_old 上一帧（A8）不用再留。
// 按 mapfc_hold_step 放掉四色底图的像素、或者向手机要（G,MR）；drop_old 时放掉上一帧
void ride_map_fc_tick(int64_t now_ms, bool fc_ok, bool cls, bool drop_old);
// 让内存（选择页缩略图分配失败时、进选择页时）：level 1 放掉上一帧（A8，只是过渡用）；level 2 再放掉四色底图的像素
// （只在手机认 G,MR 时：收到过 fmt 2 帧；之后地图表盘要用时照 A4 向手机要回来）。返回放掉的字节数
size_t ride_map_trim(int level);
// #o、C：清掉原路线（'M' type 4，G16）。没有就什么都不做
void ride_map_ghost_clear(void);
// 地图各块现在占的 PSRAM 字节（内存日志用）：四色底图像素、全彩帧、上一帧、路线（含原路线）
void ride_map_bytes(size_t *raster, size_t *fc, size_t *fc_old, size_t *route);
// 收 'M' 的缓冲用 PSRAM
void *ride_map_alloc(size_t n);
void ride_map_free(void *p);

// 导航数据过期（表盘「数据中断」、devlink 自动标记共用）：
//   1. 导航中 6 秒没收到手机的任何消息：App 或蓝牙整条通路断了。
//   2. App 在发 #SA 导航心跳，但 6 秒没来新的：App 还活着（车速、心跳照发），高德不出导航了。
//      方向距离消息不能拿来判断：1 公里以上距离按 100 米取整、内容不变不发，长直路上十几秒才来一条。
//      到达页、巡航时 App 不发心跳，不按第 2 条判断。
#define NAV_STALE_MS 6000
static inline bool ride_nav_stale(const ride_state_t *s, int64_t now)
{
    if (!s->phone_connected || !s->nav_active) return false;
    if (now - s->phone_msg_ms > NAV_STALE_MS) return true;
    return s->nav_alive_ms > 0 && s->nav_dir != 'A' && !s->cruise && now - s->nav_alive_ms > NAV_STALE_MS;
}
