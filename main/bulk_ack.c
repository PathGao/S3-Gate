#include "bulk_ack.h"
#include <stdio.h>
#include <string.h>

static bool type_ok(uint8_t t) { return t >= 1 && t <= BULK_ACK_TYPES; }

void bulk_ack_reset(bulk_ack_t *a)
{
    uint32_t g = a->gen + 1;
    memset(a, 0, sizeof *a);
    a->gen = g;
}

uint32_t bulk_ack_judging(bulk_ack_t *a, uint8_t type, uint8_t id)
{
    if (type_ok(type)) {
        a->id[type - 1] = id;
        a->st[type - 1] = BA_JUDGING;
    }
    return a->gen;
}

bool bulk_ack_dup(const bulk_ack_t *a, uint8_t type, uint8_t id)
{
    if (!type_ok(type)) return true;
    return !(a->id[type - 1] == id && a->st[type - 1] == BA_JUDGING);
}

bulk_ack_do_t bulk_ack_done(bulk_ack_t *a, uint8_t type, uint8_t id, uint32_t gen, bool ok)
{
    if (!type_ok(type) || gen != a->gen) return BA_NONE;
    int i = type - 1;
    if (a->id[i] != id || a->st[i] != BA_JUDGING) return BA_NONE;   // 这一类型已经在收新的一份
    a->st[i] = ok ? BA_OK : BA_IDLE;
    return ok ? BA_SEND_K : BA_DROP;
}

void bulk_ack_sent(bulk_ack_t *a, uint8_t type, uint8_t id, bool sent)
{
    if (!type_ok(type) || a->id[type - 1] != id) return;
    uint8_t *st = &a->st[type - 1];
    if (*st == BA_OK || *st == BA_OWED) *st = sent ? BA_OK : BA_OWED;
}

bool bulk_ack_owed(const bulk_ack_t *a, int i, uint8_t *type, uint8_t *id)
{
    if (i < 0 || i >= BULK_ACK_TYPES || a->st[i] != BA_OWED) return false;
    *type = (uint8_t)(i + 1);
    *id = a->id[i];
    return true;
}

// ---- 缺片回报 ----

bool bulk_miss_chunk(bulk_ack_t *a, uint8_t type, bool last, int64_t now)
{
    if (!type_ok(type)) return false;
    bulk_miss_t *m = &a->miss[type - 1];
    m->fresh = true;
    m->last_ms = now;
    return last && (!m->sent || now - m->sent_ms >= BULK_MISS_GAP_MS);
}

bool bulk_miss_idle(const bulk_ack_t *a, uint8_t type, int64_t now, int64_t *wait_ms)
{
    *wait_ms = 0;
    if (!type_ok(type)) return false;
    const bulk_miss_t *m = &a->miss[type - 1];
    if (!m->fresh) return false;
    int64_t due = m->last_ms + BULK_MISS_IDLE_MS;
    if (m->sent && m->sent_ms + BULK_MISS_GAP_MS > due) due = m->sent_ms + BULK_MISS_GAP_MS;
    if (now >= due) return true;
    *wait_ms = due - now;
    return false;
}

void bulk_miss_sent(bulk_ack_t *a, uint8_t type, int64_t now)
{
    if (!type_ok(type)) return;
    bulk_miss_t *m = &a->miss[type - 1];
    m->fresh = false;
    m->sent = true;
    m->sent_ms = now;
}

void bulk_miss_clear(bulk_ack_t *a, uint8_t type)
{
    if (type_ok(type)) a->miss[type - 1].fresh = false;
}

static bool got(const uint8_t *bits, unsigned i) { return bits[i >> 3] & (1u << (i & 7)); }

int bulk_miss_fmt(char *out, size_t cap, uint8_t type, uint8_t id, uint16_t parts, const uint8_t *bits)
{
    int n = snprintf(out, cap, "G,MN,%u,%u,%u", type, id, parts);
    if (n < 0 || (size_t)n >= cap) return 0;
    int ranges = 0;
    for (unsigned i = 0; i < parts;) {
        if (got(bits, i)) { i++; continue; }
        unsigned j = i;
        while (j + 1 < parts && !got(bits, j + 1)) j++;
        char r[16];
        int k = j == i ? snprintf(r, sizeof r, ",%u", i) : snprintf(r, sizeof r, ",%u-%u", i, j);
        if ((size_t)(n + k) >= cap) break;   // 放不下：先报前面的
        memcpy(out + n, r, (size_t)k + 1);
        n += k;
        ranges++;
        i = j + 1;
    }
    if (!ranges) {
        out[0] = 0;
        return 0;
    }
    return n;
}
