#pragma once
// 日志上传的游标和打包（LOG 帧的 payload）。纯逻辑，调用方持锁；主机上测 test/test_dl_frame.c。
//
// 平时一个主游标从旧到新顺序发；没连手机时游标不动，连上后接着补发，被覆盖的条数报在 #L 行的 lost 里。
// 打标记（人按键、mark 命令、自动标记）时要「前后 60 秒的日志优先上传」：主游标还没走到「标记前 60 秒」那条，
// 就开一个优先游标从那条开始发，一直发到标记后 60 秒、追上最新；主游标先停在优先段起点前。
// 优先段发完记成「跳过段」，主游标走到那里直接跳过去，每条日志只发一次。接收端按每帧 #L 行里的起始序号排序。
//
//     旧 ───────────────── 主游标 ──────────── 标记前60s ════ 优先段 ════ 新
//                          ↑ 后发                ↑ 先发
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "dl_ring.h"

typedef struct {
    dl_cursor_t main;
    bool prio_on;
    dl_cursor_t prio;
    uint32_t prio_from;    // 优先段起点序号
    uint32_t prio_until;   // 发到这个毫秒（标记后 60 秒）之后、追上最新才结束
    bool skip_on;
    uint32_t skip_from;    // 主游标走到 [skip_from, skip_to.seq) 跳到 skip_to
    dl_cursor_t skip_to;
} dl_logq_t;

void dl_logq_init(dl_logq_t *q, const dl_ring_t *r);
// 在 now_ms 打了标记：back_ms 之前到 fwd_ms 之后的日志优先发
void dl_logq_mark(dl_logq_t *q, const dl_ring_t *r, uint32_t now_ms, uint32_t back_ms, uint32_t fwd_ms);
// 每次打包前调（持锁）：优先段发完收尾、主游标走到跳过段时跳过去
void dl_logq_tidy(dl_logq_t *q, const dl_ring_t *r, uint32_t now_ms);
// 打一帧 LOG payload 到 out（cap 字节）：第一行 "#L <first_seq> <lost>"，之后每行 "<ms>\t<正文>"。
// rec 是读一条用的临时缓冲（≥ DL_REC_MAX + 1）。没有可发的返回 0。
// 游标先在副本上动，调用方确认发出去以后才 dl_logq_commit；发不出去就丢掉副本，下次重打同样内容。
size_t dl_logq_pack(const dl_logq_t *q, dl_logq_t *next, const dl_ring_t *r, uint32_t now_ms, char *out, size_t cap,
                    char *rec, size_t rec_cap);
static inline void dl_logq_commit(dl_logq_t *q, const dl_logq_t *next) { *q = *next; }
