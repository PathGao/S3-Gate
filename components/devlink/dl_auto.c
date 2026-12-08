#include "dl_auto.h"
#include <string.h>

bool dl_moving(bool src_valid, float kmh, int64_t speed_ms, int64_t now)
{
    return src_valid && kmh > DL_MOVING_KMH && now - speed_ms < DL_SPEED_STALE_MS;
}

const char *dl_busy(const dl_quiet_in_t *q)
{
    if (q->phone && q->nav_active && q->nav_dir != 'A' && q->nav_dist_m >= 0 && q->nav_dist_m < DL_NEAR_TURN_M)
        return "turn";
    if (q->popup) return "popup";
    if (q->touch_ms && q->now - q->touch_ms < DL_TOUCH_QUIET_MS) return "touch";
    return NULL;
}

void dl_key_init(dl_key_t *k) { memset(k, 0, sizeof *k); }

dl_key_ev_t dl_key_step(dl_key_t *k, bool pressed, int64_t now)
{
    if (pressed != k->raw) {
        k->raw = pressed;
        k->raw_ms = now;
    }
    if (k->raw != k->down && now - k->raw_ms >= DL_KEY_DEBOUNCE_MS) {
        k->down = k->raw;
        if (k->down) {
            k->down_ms = now;
            k->held = k->capped = false;
            return DL_KEY_NONE;
        }
        // 松开
        if (k->capped) return DL_KEY_NONE;
        if (k->held) return DL_KEY_HOLD_END;
        return DL_KEY_SHORT;
    }
    if (k->down && !k->held && now - k->down_ms >= DL_KEY_HOLD_MS) {
        k->held = true;
        return DL_KEY_HOLD_START;
    }
    if (k->down && k->held && !k->capped && now - k->down_ms >= DL_KEY_HOLD_MS + DL_KEY_HOLD_MAX_MS) {
        k->capped = true;
        return DL_KEY_HOLD_END;
    }
    return DL_KEY_NONE;
}

void dl_errwin_init(dl_errwin_t *w, int secs)
{
    memset(w, 0, sizeof *w);
    w->n = secs < 1 ? 1 : secs > DL_ERRWIN_MAX ? DL_ERRWIN_MAX : secs;
}

uint32_t dl_errwin_push(dl_errwin_t *w, uint32_t n)
{
    w->b[w->pos] = n > 0xFFFF ? 0xFFFF : (uint16_t)n;
    w->pos = (w->pos + 1) % w->n;
    uint32_t s = 0;
    for (int i = 0; i < w->n; i++) s += w->b[i];
    return s;
}

void dl_auto_init(dl_auto_t *a) { memset(a, 0, sizeof *a); }

const char *dl_auto_step(dl_auto_t *a, const dl_auto_cfg_t *cfg, const dl_auto_in_t *in)
{
    const char *why = NULL;
    if (in->moving) a->moving_ms = in->now;
    bool stale = in->nav_stale && a->moving_ms && in->now - a->moving_ms <= DL_STALE_MOVING_MS;
    if (!stale) a->stale_on = false;
    // 手机断开那一拍，手机车速已经作废（ble.c 断开时清掉），所以看的是上一拍还在不在动
    if (a->started && a->prev_phone && !in->phone && a->prev_moving &&
        (!a->last_drop_ms || in->now - a->last_drop_ms >= cfg->cooldown_ms)) {
        a->last_drop_ms = in->now;
        why = "phone_drop_moving";
    } else if (stale && !a->stale_on && (!a->last_stale_ms || in->now - a->last_stale_ms >= cfg->cooldown_ms)) {
        a->last_stale_ms = in->now;
        a->stale_on = true;
        why = "nav_stale_moving";
    } else if (in->err_win > cfg->err_n && (!a->last_err_ms || in->now - a->last_err_ms >= cfg->cooldown_ms)) {
        a->last_err_ms = in->now;
        why = "log_errors";
    } else if (!a->heap_done && in->heap_min < cfg->heap_min) {
        a->heap_done = true;
        why = "heap_low";
    }
    a->started = true;
    a->prev_phone = in->phone;
    a->prev_moving = in->moving;
    return why;
}

const char *dl_auto_boot(const char *reset)
{
    static const char *const BAD[] = {"panic", "int_wdt", "task_wdt", "wdt"};
    for (unsigned i = 0; i < sizeof BAD / sizeof BAD[0]; i++)
        if (strcmp(reset, BAD[i]) == 0) return BAD[i];
    return NULL;
}
