#pragma once
// 日志环形缓冲：变长记录，满了丢最老的。纯逻辑不加锁（调用方加），主机上测 test/test_dl_ring.c。
// 记录格式：u32 序号、u32 毫秒、u16 长度、正文（不含结尾 0）。字节按模绕回，记录可以跨过缓冲末尾。
// 上传方拿一个游标（序号 + 偏移）往后读；游标的序号比最老记录还旧，说明中间被覆盖了，读的时候从最老的开始并报告丢了几条。
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DL_REC_HDR 10
#define DL_REC_MAX 512   // 单条正文上限，超出截断

typedef struct {
    uint8_t *buf;
    uint32_t size;
    uint32_t tail;       // 最老记录的偏移
    uint32_t used;       // 已用字节
    uint32_t first_seq;  // 最老记录的序号
    uint32_t next_seq;   // 下一条要写的序号
} dl_ring_t;

typedef struct {
    uint32_t seq;
    uint32_t off;
} dl_cursor_t;

void dl_ring_init(dl_ring_t *r, uint8_t *buf, uint32_t size);

// 写一条，返回它的序号
uint32_t dl_ring_put(dl_ring_t *r, uint32_t ms, const char *text, size_t len);

// 游标指向最老记录（从头读）或下一条要写的位置（只读以后的新记录）
dl_cursor_t dl_ring_oldest(const dl_ring_t *r);
dl_cursor_t dl_ring_newest(const dl_ring_t *r);

// 从游标往后读一条，写进 text（带结尾 0），成功返回 true 并前移游标。*lost 是游标落后被覆盖掉的条数。
// 没有新记录返回 false。
bool dl_ring_next(const dl_ring_t *r, dl_cursor_t *c, uint32_t *seq, uint32_t *ms, char *text, size_t cap,
                  uint32_t *lost);

// 找最近 back_ms 毫秒内最老的那条，返回指向它的游标（打标记时截取前一段用）
dl_cursor_t dl_ring_since(const dl_ring_t *r, uint32_t now_ms, uint32_t back_ms);
