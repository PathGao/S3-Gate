#include "dl_valid.h"

void dl_valid_init(dl_valid_t *v, bool pending, bool need_phone)
{
    *v = (dl_valid_t){.pending = pending, .need_phone = pending && need_phone};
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
    if (phone_up) v->phone_seen = true;
    if (!ui_alive) v->ui_up = 0;
    else if (!v->ui_up) v->ui_up = now ? now : 1;   // 0 表示「没活着」，开机第 0 毫秒记成 1
    bool stable = v->ui_up && now - v->ui_up >= DL_VALID_STABLE_MS;
    bool phone_ok = !v->need_phone || v->phone_seen;
    if (stable && phone_ok) {
        if (v->mark_fails >= DL_VALID_MARK_TRIES) return rollback(v, "mark_failed");
        return DL_VALID_MARK;
    }
    if (v->need_phone && !v->phone_seen && now >= DL_VALID_PHONE_MS) return rollback(v, "no_phone_90s");
    if (now >= DL_VALID_TOTAL_MS) return rollback(v, "selftest_timeout");
    return DL_VALID_NONE;
}

void dl_valid_marked(dl_valid_t *v, bool ok)
{
    if (ok) v->pending = false;
    else v->mark_fails++;
}

void dl_valid_rollback_failed(dl_valid_t *v) { v->rb_fails++; }
