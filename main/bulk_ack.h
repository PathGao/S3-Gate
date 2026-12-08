#pragma once
// 'M' 大块数据收齐以后的「回不回 K」账本（docs/motonav-protocol.md 2.15、docs/operation-logic.md 10.10）。
// 收齐在 NimBLE 主机任务里，解压（ride_map_feed，一帧 15–35 ms，估计）挪到低优先级工作任务里做，
// 主机任务不再被卡住、ACL 缓冲不会因此用完丢片。语义不变：合格才回 K，不合格不回、这一类型从头收（App 8 秒后整份重发）。
// 账本只在主机任务里读写；工作任务解完把结果投回主机任务（ble.c）。纯逻辑，主机测试 test/test_bulk_ack.c。
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BULK_ACK_TYPES 5
#define BULK_MISS_IDLE_MS 300   // 一份没收齐、这么久没来新片：回报缺哪些（最后一片丢了也靠它）
#define BULK_MISS_GAP_MS 250    // 同一类型两次回报至少隔这么久

// 缺片回报（能力位 17，docs/motonav-protocol.md 2.15「缺片回报」）：每类型一份
typedef struct {
    int64_t last_ms;     // 最近一片到的时间
    int64_t sent_ms;     // 上次回报的时间
    bool fresh;          // 上次回报以后又来过片（没来过就不再报，免得对着不补的老 App 一直发）
    bool sent;           // 本连接这一类型回报过
} bulk_miss_t;

enum { BA_IDLE, BA_JUDGING, BA_OK, BA_OWED };   // 没事 / 在解 / 合格回过 K / 合格但 K 没发出去

typedef struct {
    uint8_t id[BULK_ACK_TYPES];
    uint8_t st[BULK_ACK_TYPES];
    uint32_t gen;        // 每次连上加一：上一次连接排队的结果回来时不认
    bulk_miss_t miss[BULK_ACK_TYPES];
} bulk_ack_t;

typedef enum { BA_NONE, BA_SEND_K, BA_DROP } bulk_ack_do_t;

// 连上、断开：清账，gen 加一
void bulk_ack_reset(bulk_ack_t *a);
// 收齐、交给工作任务了：这一份进「在解」，返回现在的 gen（随任务带走）
uint32_t bulk_ack_judging(bulk_ack_t *a, uint8_t type, uint8_t id);
// 收齐以后又来重复片（motonav_bulk_feed 返回 true、take 拿不到）：在解的不回，解完合格的再回一次
bool bulk_ack_dup(const bulk_ack_t *a, uint8_t type, uint8_t id);
// 工作任务解完：过期（gen 不同、这一类型已换编号）的不管；合格回 K；不合格要 motonav_bulk_drop
bulk_ack_do_t bulk_ack_done(bulk_ack_t *a, uint8_t type, uint8_t id, uint32_t gen, bool ok);
// 发 K 的结果：没发出去（通知缓冲满等）记成欠着，tick 里补
void bulk_ack_sent(bulk_ack_t *a, uint8_t type, uint8_t id, bool sent);
// 第 i 类欠着 K 吗（i = 类型 - 1）；欠着时 *type、*id 是要补的那条
bool bulk_ack_owed(const bulk_ack_t *a, int i, uint8_t *type, uint8_t *id);

// ---- 缺片回报 ----
// 来了一片、这一份还没收齐（last = 这片是最后一片 seq == parts-1）。返回 true：马上回报
bool bulk_miss_chunk(bulk_ack_t *a, uint8_t type, bool last, int64_t now);
// 定时查：这一类型该不该按「停了 BULK_MISS_IDLE_MS」回报。*wait_ms 填还要等多久（不该报且还在等时 > 0）
bool bulk_miss_idle(const bulk_ack_t *a, uint8_t type, int64_t now, int64_t *wait_ms);
// 回报发了（或收齐了、丢了）：等下一片来了再说
void bulk_miss_sent(bulk_ack_t *a, uint8_t type, int64_t now);
void bulk_miss_clear(bulk_ack_t *a, uint8_t type);
// 格式化 "G,MN,<type>,<id>,<parts>,<缺的片>"：缺的片写成 "a" 或 "a-b"，逗号隔开，从小到大，放不下的截掉（下一轮再报）。
// bits 是 motonav 的收片位图。返回长度；没缺片或连一段都放不下返回 0
int bulk_miss_fmt(char *out, size_t cap, uint8_t type, uint8_t id, uint16_t parts, const uint8_t *bits);
