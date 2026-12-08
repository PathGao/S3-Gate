#pragma once
// 音乐频谱：让 car_waveclock、car_wave 的条条跟着正在放的音乐跳。
//
// 两个来源，优先级 手机 > 麦克风 > 平线：
//   手机  #SV,<频段数>,<每段两位十六进制>（docs/motonav-protocol.md 2.18，能力位 16）。手机用 Visualizer 取系统输出的 FFT 压成频段
//   麦克风 仪表自带 ES7210（music_mic.c）。只在条条表盘开着、手机 0.5 秒没来频谱时开，算完只留频段高度，声音不存、不发
// 两个来源压频段、自动增益、平滑的算法一样（本文件的 ms_bands / ms_agc_step；手机上是 core/phone/Spectrum.kt，照这里写）。
//
// 数据存在 ride_state 的 spec_src / spec_n / spec / spec_ms。表盘用 ms_view_step 取显示值：切换来源和断了以后都按时间常数平滑过去，
// 断了 0.5 秒后落回平线。
// 纯 C，主机上测：test/test_music_spec.c。ESP_PLATFORM 下另有接蓝牙的 music_spec_on_phone。
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "ride_state.h"

#define MS_MAX 32            // 协议允许的最多频段数（ride_state.spec 的长度）
#define MS_BANDS 16          // 手机和麦克风都压成 16 段
#define MS_FRESH_MS 500      // 超过这么久没新数据算断了
#define MS_F_LO 60.0f        // 频段下沿 Hz
#define MS_F_HI 8000.0f      // 频段上沿 Hz（不超过奈奎斯特频率）

enum { MS_SRC_NONE, MS_SRC_PHONE, MS_SRC_MIC };

// ---- 协议 #SV ----
// 是不是 #SV 消息（前面的空白跳过）。ble.c 在 s3ext 之前先看这个
bool music_spec_is_msg(const uint8_t *p, size_t n);
// 解析 #SV,<n>,<2n 位十六进制>。n 1..32；格式不对返回 -1。合法时返回 n、各段写进 out
int music_spec_parse(const uint8_t *p, size_t n, uint8_t out[MS_MAX]);
// 写 #SV 消息，返回长度；n 越界或 buf 不够返回 -1
int music_spec_fmt(char *buf, size_t size, const uint8_t *v, int n);

// ---- 存、选来源 ----
// 写进状态。手机的总是收；麦克风的在手机数据还新（0.5 秒内）时不收，返回 false
bool music_spec_apply(ride_state_t *s, int src, const uint8_t *v, int n, int64_t now_ms);
// 现在有效的来源：最近 0.5 秒内写过的那个，否则 MS_SRC_NONE
int music_spec_source(const ride_state_t *s, int64_t now_ms);
// 手机频谱还新：麦克风据此决定开不开
bool music_spec_phone_fresh(const ride_state_t *s, int64_t now_ms);

// ---- 频段压缩、自动增益、平滑（手机和麦克风共用的算法）----
// mag：FFT 幅度，下标 0..nbins-1，第 k 个的频率 k*bin_hz。分成 nb 段，按对数等分 MS_F_LO..min(MS_F_HI, 最高频率)；
// 每段取段内各点幅度的均方根，段内一个点都没有时取离段中心最近的那个点
void ms_bands(const float *mag, int nbins, float bin_hz, int nb, float *out);

typedef struct {
    float floor_db;          // 所有段（不补倾斜）都低于这个算安静，输出全 0
    float peak_db;           // 跟踪的最响那段的 dB：比它响马上跟上，安静时每秒落 MS_AGC_FALL_DB
    float lvl[MS_MAX];       // 平滑后的 0..1
} ms_agc_t;
#define MS_AGC_RANGE_DB 36.0f   // 峰值往下这么多 dB 算 0
#define MS_AGC_FALL_DB 6.0f     // 峰值每秒最多落几 dB（自动增益放大得慢，免得一停顿就把底噪放大）
#define MS_TILT_DB 3.0f         // 每高一个倍频程补几 dB（音乐高频能量少，不补右边永远是平的）
#define MS_UP_S 0.03f           // 上升时间常数：快
#define MS_DOWN_S 0.18f         // 下降时间常数：慢
void ms_agc_init(ms_agc_t *a, float floor_db);
// 一帧：band 是 ms_bands 的输出，dt_s 离上一帧的秒数。out 写 0..255。返回有没有不为 0 的段
bool ms_agc_step(ms_agc_t *a, const float *band, int nb, float dt_s, uint8_t *out);

// 实数 FFT 幅度：pcm 取 n 个点（n 是 2 的幂，≤ 1024），先加汉宁窗。re、im 是 n 个 float 的工作区，
// mag 写 n/2+1 个幅度（满幅正弦在它那一点约 n/4）
void ms_fft_mag(const int16_t *pcm, int n, float *re, float *im, float *mag);

// ---- 表盘显示 ----
typedef struct {
    float v[MS_MAX];         // 显示中的高度 0..1
    float t[MS_MAX];         // 目标
    int n;                   // 段数，0 = 还没有过数据
    int64_t ms;              // 上一次 step 的时间，0 = 刚重置（下一次直接跳到目标）
} ms_view_t;
#define MS_VIEW_UP_S 0.05f       // 显示的上升时间常数
#define MS_VIEW_DOWN_S 0.15f     // 显示的下降时间常数（断了以后落回平线约 0.5 秒）
void ms_view_reset(ms_view_t *v);
// 按当前状态往目标走一步。返回 true = 还在动（表盘要接着刷：uk_anim_for）
bool ms_view_step(ms_view_t *v, const ride_state_t *s, int64_t now_ms);
// 从没收到过任何频谱（演示模式据此保留演示画面）
bool ms_view_never(const ride_state_t *s);
// x 0..1 处的高度（段之间三次插值，两头夹住），0..1
float ms_view_at(const ms_view_t *v, float x);

// 演示固件（CONFIG_S3GATE_DEMO）：没收到过频谱时表盘画演示画面，不画平线。主机预览也当演示
bool music_spec_demo(void);

// 条条表盘开着：表盘 create 时置 true、destroy 时置 false。麦克风只在这时开
void music_spec_want(bool on);
bool music_spec_wanted(void);

// 最近一次收到手机频谱的时间（不加锁，麦克风任务据此决定开不开），0 = 没收到过
int64_t music_spec_phone_ms(void);

#ifdef ESP_PLATFORM
// 蓝牙收到 #SV（ble.c 调，蓝牙任务里）：解析、写进 ride_state
void music_spec_on_phone(const uint8_t *p, size_t n, int64_t now_ms);
#endif
