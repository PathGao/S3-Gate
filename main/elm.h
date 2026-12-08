#pragma once
// ELM327 文本协议的纯函数部分：按 '>' 分帧、判回包类型、解 Mode 01 回包、PID 换算、支持表。
// 不碰蓝牙和 FreeRTOS，主机上测：test/test_elm.c。设计见 docs/obd-adapter.md 第 7 节。
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// ---- 分帧 ----
// 适配器每答完一条就发 '>' 提示符。蓝牙通知按 MTU 切包，一条回包可能分几包到，也可能一包里有半条。
#define ELM_FRAME_MAX 384
typedef struct {
    char buf[ELM_FRAME_MAX];
    int n;
    bool over;   // 这一帧超长，内容已丢，交出时当乱码
} elm_rx_t;
void elm_rx_reset(elm_rx_t *r);
// 喂一包字节。每凑齐一帧（遇到 '>'）调一次 on_frame(文本, ctx)，文本不含 '>'，NUL 结尾。返回交出的帧数
int elm_rx_feed(elm_rx_t *r, const uint8_t *p, size_t n, void (*on_frame)(const char *txt, void *ctx), void *ctx);

// ---- 回包类型 ----
typedef enum {
    ELM_R_EMPTY,     // 只有空行或 SEARCHING...
    ELM_R_OK,        // OK
    ELM_R_DATA,      // 至少一行十六进制数据
    ELM_R_NODATA,    // NO DATA
    ELM_R_UNKNOWN,   // ?：命令不认或被打断
    ELM_R_STOPPED,   // STOPPED：发命令时适配器还在收上一条
    ELM_R_ERROR,     // UNABLE TO CONNECT、CAN ERROR、BUS INIT...ERROR、BUFFER FULL 等
    ELM_R_BANNER,    // 带 ELM327 字样：版本号（ATI、ATZ、ATWS 的回答，或适配器自己重启后主动发）
    ELM_R_TEXT,      // 其他可读文本，例如 ATRV 的「12.6V」、ATDPN 的「A6」
    ELM_R_GARBLE,    // 乱码或超长
} elm_kind_t;
elm_kind_t elm_classify(const char *txt);

// ---- Mode 01 回包 ----
typedef struct {
    uint8_t pid;
    uint8_t n;       // 数据字节数
    uint8_t d[4];
} elm_val_t;
// 每个 PID 的数据字节数，不认识的返回 0
int elm_pid_len(uint8_t pid);
// 从回包里找 41 开头的报文，按 PID 长度逐个切出值。几个电脑都回答时：同一 PID 取第一个，
// 支持表（00 20 40 … C0）各家按位或。认识 CAN 多帧（「00A」+「0:…」「1:…」）。返回值个数
int elm_parse_01(const char *txt, elm_val_t *out, int max);
// ATRV 回答「12.6V」→ 12.6。不是这个格式返回 false
bool elm_parse_volt(const char *txt, float *v);
// ATDPN 回答「A6」或「6」→ 6。返回 0 = 没认出
int elm_parse_proto(const char *txt);
// 协议号 6–9 是 CAN（ISO 15765-4），7、9 是 29 位报头
static inline bool elm_proto_can(int p) { return p >= 6 && p <= 9; }

// ---- 支持表 ----
// bm[k] 是 01(k*0x20) 的 4 字节回答（大端），覆盖 PID k*0x20+1 .. k*0x20+0x20
#define ELM_BM_N 7
bool elm_pid_supported(const uint32_t bm[ELM_BM_N], uint8_t pid);
static inline uint32_t elm_bm_word(const elm_val_t *v)
{
    return (uint32_t)v->d[0] << 24 | (uint32_t)v->d[1] << 16 | (uint32_t)v->d[2] << 8 | v->d[3];
}

// ---- 换算（SAE J1979），d 是数据字节 A B C D ----
static inline int elm_rpm(const uint8_t *d) { return (d[0] * 256 + d[1]) / 4; }
static inline int elm_kmh(const uint8_t *d) { return d[0]; }
static inline int elm_temp(const uint8_t *d) { return d[0] - 40; }            // 05 水温、0F 进气、46 环境
static inline int elm_pct(const uint8_t *d) { return (d[0] * 100 + 127) / 255; } // 2F 油量、11 油门
static inline float elm_ecu_volt(const uint8_t *d) { return (d[0] * 256 + d[1]) / 1000.0f; }  // 42
static inline float elm_maf(const uint8_t *d) { return (d[0] * 256 + d[1]) / 100.0f; }         // 10 g/s
// 04 发动机负荷也用 elm_pct
// A6 总里程：4 字节无符号，单位 0.1 km
static inline float elm_odo_km(const uint8_t *d)
{
    return ((uint32_t)d[0] << 24 | (uint32_t)d[1] << 16 | (uint32_t)d[2] << 8 | d[3]) / 10.0f;
}
// A4 变速箱实际档位：A 的第 1 位 = 档位有效，B 高 4 位 = 档位号。返回 '1'..'9'，其余（含 0）返回 0。
// 0 在标准里没说清是空挡还是不知道，不当 'N' 用；A4 也不报 P、R
char elm_gear_a4(const uint8_t *d);
