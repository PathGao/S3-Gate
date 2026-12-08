#include "dl_ring.h"
#include <string.h>

static void wr(dl_ring_t *r, uint32_t off, const void *src, uint32_t n)
{
    off %= r->size;
    uint32_t a = r->size - off < n ? r->size - off : n;
    memcpy(r->buf + off, src, a);
    memcpy(r->buf, (const uint8_t *)src + a, n - a);
}

static void rd(const dl_ring_t *r, uint32_t off, void *dst, uint32_t n)
{
    off %= r->size;
    uint32_t a = r->size - off < n ? r->size - off : n;
    memcpy(dst, r->buf + off, a);
    memcpy((uint8_t *)dst + a, r->buf, n - a);
}

static uint32_t rd32(const dl_ring_t *r, uint32_t off)
{
    uint8_t b[4];
    rd(r, off, b, 4);
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

static uint16_t rd16(const dl_ring_t *r, uint32_t off)
{
    uint8_t b[2];
    rd(r, off, b, 2);
    return (uint16_t)(b[0] | b[1] << 8);
}

void dl_ring_init(dl_ring_t *r, uint8_t *buf, uint32_t size)
{
    memset(r, 0, sizeof *r);
    r->buf = buf;
    r->size = size;
}

uint32_t dl_ring_put(dl_ring_t *r, uint32_t ms, const char *text, size_t len)
{
    if (len > DL_REC_MAX) len = DL_REC_MAX;
    uint32_t n = DL_REC_HDR + (uint32_t)len;
    if (n > r->size) return r->next_seq;   // 缓冲比一条还小，不写
    while (r->size - r->used < n) {        // 丢最老的直到放得下
        uint32_t old = DL_REC_HDR + rd16(r, r->tail + 8);
        r->tail = (r->tail + old) % r->size;
        r->used -= old;
        r->first_seq++;
    }
    uint32_t head = (r->tail + r->used) % r->size;
    uint32_t seq = r->next_seq++;
    uint8_t h[DL_REC_HDR] = {(uint8_t)seq, (uint8_t)(seq >> 8), (uint8_t)(seq >> 16), (uint8_t)(seq >> 24),
                             (uint8_t)ms,  (uint8_t)(ms >> 8),  (uint8_t)(ms >> 16),  (uint8_t)(ms >> 24),
                             (uint8_t)len, (uint8_t)(len >> 8)};
    wr(r, head, h, DL_REC_HDR);
    wr(r, head + DL_REC_HDR, text, (uint32_t)len);
    r->used += n;
    return seq;
}

dl_cursor_t dl_ring_oldest(const dl_ring_t *r) { return (dl_cursor_t){r->first_seq, r->tail}; }

dl_cursor_t dl_ring_newest(const dl_ring_t *r)
{
    return (dl_cursor_t){r->next_seq, (r->tail + r->used) % r->size};
}

bool dl_ring_next(const dl_ring_t *r, dl_cursor_t *c, uint32_t *seq, uint32_t *ms, char *text, size_t cap,
                  uint32_t *lost)
{
    *lost = 0;
    // 序号用差值比较，绕过 32 位回绕
    if ((int32_t)(c->seq - r->first_seq) < 0) {
        *lost = r->first_seq - c->seq;
        *c = dl_ring_oldest(r);
    }
    if (c->seq == r->next_seq) return false;
    *seq = rd32(r, c->off);
    *ms = rd32(r, c->off + 4);
    uint32_t len = rd16(r, c->off + 8);
    uint32_t take = len < cap - 1 ? len : (uint32_t)cap - 1;
    rd(r, c->off + DL_REC_HDR, text, take);
    text[take] = 0;
    c->off = (c->off + DL_REC_HDR + len) % r->size;
    c->seq++;
    return true;
}

dl_cursor_t dl_ring_since(const dl_ring_t *r, uint32_t now_ms, uint32_t back_ms)
{
    dl_cursor_t c = dl_ring_oldest(r);
    while (c.seq != r->next_seq) {
        uint32_t ms = rd32(r, c.off + 4);
        if ((int32_t)(now_ms - ms) <= (int32_t)back_ms) break;
        c.off = (c.off + DL_REC_HDR + rd16(r, c.off + 8)) % r->size;
        c.seq++;
    }
    return c;
}
