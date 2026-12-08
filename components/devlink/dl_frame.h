#pragma once
// 上行帧（docs/devlink.md 第 1 节）和发送限速。纯逻辑，主机上测 test/test_dl_frame.c。
//   0x01 | type u8 | seq u16 LE | payload（≤ MTU-3-4 字节）
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DL_MAGIC 0x01
#define DL_HDR 4
enum { DL_T_LOG = 1, DL_T_METRIC, DL_T_EVENT, DL_T_AUDIO, DL_T_AUDIO_END, DL_T_CORE, DL_T_CORE_END, DL_T_SNAP, DL_T_SNAP_END, DL_T_N };

// 这个 MTU 下一帧最多带多少字节 payload（ATT 通知头 3 字节、帧头 4 字节）。MTU 太小返回 0
size_t dl_frame_cap(int mtu);
// 写一帧到 out，返回总长度。seq 由调用方按 type 各自递增
size_t dl_frame_put(uint8_t *out, uint8_t type, uint16_t seq, const void *payload, size_t n);

// 限速：令牌桶，DL_RATE 字节/秒，最多攒 DL_BURST 字节。
// 高优先级（LOG、METRIC、EVENT）有令牌就发；低优先级（AUDIO、CORE）要多留 DL_RESERVE 给高优先级，
// 并且 App 正在发地图块（map_busy）时完全让路。
#define DL_RATE 4096
#define DL_BURST 1024
#define DL_RESERVE 256

typedef struct {
    int64_t milli;    // 令牌 × 1000（按毫秒补充不丢零头）
    int64_t last_ms;
} dl_pace_t;

void dl_pace_init(dl_pace_t *p, int64_t now);
// 能发 len 字节就扣掉并返回 true
bool dl_pace_take(dl_pace_t *p, int64_t now, size_t len, bool low, bool map_busy);
// 发失败（通知缓冲满）时退回
void dl_pace_refund(dl_pace_t *p, size_t len);
