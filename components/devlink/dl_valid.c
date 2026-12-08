#include "dl_valid.h"
#include <stddef.h>

void dl_valid_init(dl_valid_t *v, bool pending, bool need_phone)
{
    *v = (dl_valid_t){.pending = pending, .need_phone = pending && need_phone, .req_ms = -1,
                      .phone_ms = -1, .ack_ms = -1, .wifi_ms = -1};
}

void dl_valid_require(dl_valid_t *v, uint32_t sid, bool need_wifi)
{
    if (!v->pending) return;
    v->need_e2e = true;
    v->need_wifi = need_wifi;
    v->sid = sid;
}

static dl_valid_act_t rollback(dl_valid_t *v, const char *why)
{
    v->rolling = true;
    v->why = why;
    return DL_VALID_ROLLBACK;
}

dl_valid_act_t dl_valid_step(dl_valid_t *v, int64_t now, bool phone_up, bool ui_alive)
{
    if (!v->pending) return DL_VALID_NONE;
    if (v->rolling) return v->rb_fails >= DL_VALID_RB_TRIES ? DL_VALID_RESTART : DL_VALID_ROLLBACK;
    if (phone_up && !v->phone_seen) {
        v->phone_seen = true;
        v->phone_ms = now;
    }
    if (!ui_alive) v->ui_up = 0;
    else if (!v->ui_up) v->ui_up = now ? now : 1;   // 0 表示「没活着」，开机第 0 毫秒记成 1
    bool stable = v->ui_up && now - v->ui_up >= DL_VALID_STABLE_MS;
    bool phone_ok = !v->need_phone || v->phone_seen;
    bool e2e_ok = !v->need_e2e || v->acked;
    bool wifi_ok = !v->need_wifi || v->wifi_ok;
    if (stable && phone_ok && e2e_ok && wifi_ok) {
        if (v->mark_fails >= DL_VALID_MARK_TRIES) return rollback(v, "mark_failed");
        return DL_VALID_MARK;
    }
    if (v->need_phone && !v->phone_seen && now >= DL_VALID_PHONE_MS) return rollback(v, "no_phone_90s");
    if (!e2e_ok && now >= DL_VALID_E2E_MS) return rollback(v, "no_e2e_ack");
    if (!wifi_ok && !v->wifi_busy && v->wifi_tries >= DL_VALID_WIFI_TRIES) return rollback(v, "no_wifi");
    if (now >= DL_VALID_TOTAL_MS) return rollback(v, wifi_ok ? "selftest_timeout" : "no_wifi");
    // 先收端到端确认，再开 WiFi：WiFi 和 BLE 共用射频，别在手机重连、等确认的时候抢
    if (!e2e_ok) {
        if (phone_up && (v->req_ms < 0 || now - v->req_ms >= DL_VALID_E2E_REQ_MS)) {
            v->req_ms = now;
            return DL_VALID_E2E_REQ;
        }
        return DL_VALID_NONE;
    }
    if (!wifi_ok && !v->wifi_busy) {
        v->wifi_busy = true;
        v->wifi_tries++;
        return DL_VALID_WIFI;
    }
    return DL_VALID_NONE;
}

const char *dl_valid_e2e_ack(dl_valid_t *v, uint32_t sid, int64_t now)
{
    if (!v->pending || !v->need_e2e || v->rolling) return "idle";
    if (sid != v->sid) return "sid";
    if (!v->acked) {
        v->acked = true;
        v->ack_ms = now;
    }
    return NULL;
}

void dl_valid_wifi_done(dl_valid_t *v, bool ok, int64_t now)
{
    v->wifi_busy = false;
    if (ok && !v->wifi_ok) {
        v->wifi_ok = true;
        v->wifi_ms = now;
    }
}

void dl_valid_marked(dl_valid_t *v, bool ok)
{
    if (ok) v->pending = false;
    else v->mark_fails++;
}

void dl_valid_rollback_failed(dl_valid_t *v) { v->rb_fails++; }
