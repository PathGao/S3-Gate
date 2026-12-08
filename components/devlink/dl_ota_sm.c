#include "dl_ota_sm.h"
#include <stddef.h>

static dl_ota_out_t out(dl_ota_act_t a, uint32_t off) { return (dl_ota_out_t){.act = a, .off = off}; }
static dl_ota_out_t why(dl_ota_act_t a, const char *r) { return (dl_ota_out_t){.act = a, .reason = r}; }

void dl_ota_init(dl_ota_t *o) { *o = (dl_ota_t){.st = DL_OTA_IDLE}; }

dl_ota_out_t dl_ota_start(dl_ota_t *o, uint32_t sid, uint32_t size, uint32_t max_size, int64_t now)
{
    if (size == 0 || size > max_size) return why(DL_OTA_REJECT, "size");
    if (o->st != DL_OTA_IDLE && sid == o->sid) return why(DL_OTA_REJECT, "same sid");
    // 接收中、退避中或待切换时来了新的 start：新的作废旧的（调用方按 BEGIN 重开 esp_ota，旧句柄在那里关）
    *o = (dl_ota_t){.st = DL_OTA_RECV, .sid = sid, .size = size, .off = 0, .last_ms = now};
    return out(DL_OTA_BEGIN, 0);
}

dl_ota_out_t dl_ota_chunk(dl_ota_t *o, uint32_t sid, uint32_t off, uint32_t len, int64_t now)
{
    if (o->st != DL_OTA_RECV || sid != o->sid) return why(DL_OTA_NONE, "stale");
    if (off != o->off || len == 0 || len > o->size - o->off) return out(DL_OTA_REQ, o->off);
    o->off += len;
    o->last_ms = now;
    dl_ota_out_t r = out(DL_OTA_WRITE, o->off);
    r.done = o->off == o->size;
    return r;
}

// 这一轮失败：没试满就进退避，试满了放弃
static dl_ota_out_t failed(dl_ota_t *o, const char *reason, int64_t now)
{
    o->tries++;
    if (o->tries >= DL_OTA_TRIES) {
        int t = o->tries;
        o->st = DL_OTA_IDLE;
        dl_ota_out_t r = why(DL_OTA_ABORT, reason);
        r.tries = t;
        return r;
    }
    o->st = DL_OTA_WAIT;
    o->retry_ms = now + (int64_t)o->tries * DL_OTA_BACKOFF_MS;
    dl_ota_out_t r = why(DL_OTA_RETRY, reason);
    r.tries = o->tries;
    return r;
}

dl_ota_out_t dl_ota_fail(dl_ota_t *o, uint32_t sid, const char *reason, int64_t now)
{
    if (o->st != DL_OTA_RECV || sid != o->sid) return why(DL_OTA_NONE, "stale");
    return failed(o, reason, now);
}

dl_ota_out_t dl_ota_verified(dl_ota_t *o, bool ok, int64_t now)
{
    if (o->st != DL_OTA_RECV || o->off != o->size) return why(DL_OTA_REJECT, "not complete");
    if (!ok) return failed(o, "verify", now);
    o->st = DL_OTA_READY;
    o->mac_ms = -1;
    o->ping_ms = now - DL_OTA_PING_MS;   // 进待切换马上就问
    return out(DL_OTA_SHOW, 0);
}

static bool mac_ok(const dl_ota_t *o, int64_t now) { return o->mac_ms >= 0 && now - o->mac_ms <= DL_OTA_MAC_MS; }

dl_ota_out_t dl_ota_apply(dl_ota_t *o, bool busy, int64_t now)
{
    if (o->st != DL_OTA_READY) return why(DL_OTA_REJECT, "not ready");
    if (busy) return why(DL_OTA_REJECT, "busy");
    if (!mac_ok(o, now)) return why(DL_OTA_REJECT, "no_mac");
    o->st = DL_OTA_IDLE;
    return out(DL_OTA_APPLY, 0);
}

const char *dl_ota_mac_ack(dl_ota_t *o, uint32_t sid, int64_t now)
{
    if (o->st != DL_OTA_READY) return "idle";
    if (sid != o->sid) return "sid";
    o->mac_ms = now;
    return NULL;
}

dl_ota_out_t dl_ota_cancel(dl_ota_t *o, const char *reason)
{
    if (o->st == DL_OTA_IDLE) return why(DL_OTA_NONE, "idle");
    o->st = DL_OTA_IDLE;
    return why(DL_OTA_ABORT, reason);
}

dl_ota_out_t dl_ota_tick(dl_ota_t *o, int64_t now, bool busy, bool phone)
{
    if (o->st == DL_OTA_RECV && now - o->last_ms >= DL_OTA_STALL_MS) return failed(o, "stall", now);
    if (o->st == DL_OTA_WAIT && now >= o->retry_ms) {
        o->st = DL_OTA_RECV;
        o->off = 0;
        o->last_ms = now;
        return out(DL_OTA_BEGIN, 0);
    }
    if (o->st == DL_OTA_READY) {
        if (!busy && mac_ok(o, now)) return dl_ota_apply(o, false, now);
        // 一直问，不只在不忙时问：忙完那一刻手上已经有新鲜的确认，马上能切
        if (phone && now - o->ping_ms >= DL_OTA_PING_MS) {
            o->ping_ms = now;
            return out(DL_OTA_PING, 0);
        }
    }
    return out(DL_OTA_NONE, 0);
}
