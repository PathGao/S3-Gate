#include "dl_logq.h"
#include <stdio.h>
#include <string.h>

static bool ge(uint32_t a, uint32_t b) { return (int32_t)(a - b) >= 0; }

void dl_logq_init(dl_logq_t *q, const dl_ring_t *r)
{
    memset(q, 0, sizeof *q);
    q->main = dl_ring_oldest(r);
}

void dl_logq_mark(dl_logq_t *q, const dl_ring_t *r, uint32_t now_ms, uint32_t back_ms, uint32_t fwd_ms)
{
    uint32_t until = now_ms + fwd_ms;
    if (q->prio_on) {   // 优先段还在发：往后延
        if (ge(until, q->prio_until)) q->prio_until = until;
        return;
    }
    dl_cursor_t s = dl_ring_since(r, now_ms, back_ms);
    uint32_t from = s.seq;
    if (q->skip_on) {   // 上一段发完了、主游标还没走到：接着上一段的末尾发，两段并成一段跳过
        s = q->skip_to;
        from = q->skip_from;
        q->skip_on = false;
    } else if (ge(q->main.seq, s.seq)) {
        return;   // 主游标已经在窗口里或更新：顺序发就是优先
    }
    q->prio_on = true;
    q->prio = s;
    q->prio_from = from;
    q->prio_until = until;
}

static uint32_t eff_seq(const dl_logq_t *q, const dl_ring_t *r)
{
    // 主游标落后到被覆盖时实际从最老那条读
    return ge(q->main.seq, r->first_seq) ? q->main.seq : r->first_seq;
}

void dl_logq_tidy(dl_logq_t *q, const dl_ring_t *r, uint32_t now_ms)
{
    if (q->prio_on && q->prio.seq == r->next_seq && ge(now_ms, q->prio_until)) {
        q->prio_on = false;   // 追上了而且窗口过了：收尾成跳过段
        q->skip_on = true;
        q->skip_from = q->prio_from;
        q->skip_to = q->prio;
    }
    if (q->skip_on && ge(eff_seq(q, r), q->skip_from)) {
        q->main = q->skip_to;
        q->skip_on = false;
    }
}

// 选这一帧从哪个游标读、读到哪个序号为止（不含）
static dl_cursor_t *pick(dl_logq_t *q, const dl_ring_t *r, uint32_t *stop)
{
    if (q->prio_on && q->prio.seq != r->next_seq) {
        *stop = r->next_seq;
        return &q->prio;
    }
    uint32_t eff = eff_seq(q, r);
    if (q->prio_on && ge(eff, q->prio_from)) return NULL;   // 优先段还没发完，主游标在它前面等
    *stop = q->prio_on ? q->prio_from : q->skip_on ? q->skip_from : r->next_seq;
    if (eff == *stop || eff == r->next_seq) return NULL;
    return &q->main;
}

size_t dl_logq_pack(const dl_logq_t *q, dl_logq_t *next, const dl_ring_t *r, uint32_t now_ms, char *out, size_t cap,
                    char *rec, size_t rec_cap)
{
    (void)now_ms;
    *next = *q;
    uint32_t stop;
    dl_cursor_t *c = pick(next, r, &stop);
    if (!c) return 0;
    size_t n = 0;
    bool first = true;
    for (;;) {
        if (!first && c->seq == stop) break;
        dl_cursor_t save = *c;
        uint32_t seq, ms, lost;
        if (!dl_ring_next(r, c, &seq, &ms, rec, rec_cap, &lost)) break;
        char pre[40];
        if (first) {
            int h = snprintf(out, cap, "#L %lu %lu\n", (unsigned long)seq, (unsigned long)lost);
            if (h < 0 || (size_t)h >= cap) { *c = save; return 0; }
            n = (size_t)h;
        }
        int p = snprintf(pre, sizeof pre, "%lu\t", (unsigned long)ms);
        size_t tl = strlen(rec), need = (size_t)p + tl + 1;
        if (n + need > cap) {
            if (!first) { *c = save; break; }
            // 一条比一帧还长：截断发出去，不卡住
            if (n + (size_t)p + 1 >= cap) { *c = save; return 0; }
            tl = cap - n - (size_t)p - 1;
        }
        memcpy(out + n, pre, (size_t)p);
        memcpy(out + n + p, rec, tl);
        n += (size_t)p + tl;
        out[n++] = '\n';
        first = false;
        if (c->seq == stop) break;
    }
    return first ? 0 : n;
}
