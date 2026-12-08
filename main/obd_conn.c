#include "obd_conn.h"
#include <string.h>

static void go(obd_conn_t *c, oc_state_t st, int64_t now)
{
    c->st = st;
    c->since = now;
}

static void wait(obd_conn_t *c, int64_t ms, int64_t now)
{
    go(c, OC_WAIT, now);
    c->until = now + ms;
}

int64_t oc_backoff_ms(uint8_t fails)
{
    int64_t ms = OC_BACKOFF_MIN_MS;
    for (int i = 1; i < fails && ms < OC_BACKOFF_MAX_MS; i++) ms *= 2;
    return ms > OC_BACKOFF_MAX_MS ? OC_BACKOFF_MAX_MS : ms;
}

void oc_init(obd_conn_t *c)
{
    memset(c, 0, sizeof *c);
}

void oc_mode(obd_conn_t *c, bool car, int64_t now)
{
    if (!car) {
        if (c->st != OC_OFF) {
            oc_init(c);
            c->since = now;
        }
        return;
    }
    if (c->st == OC_OFF) go(c, OC_SCAN, now);
}

void oc_found(obd_conn_t *c, int64_t now)
{
    if (c->st == OC_SCAN) go(c, OC_CONNECTING, now);
}

void oc_ready(obd_conn_t *c, int64_t now)
{
    if (c->st != OC_CONNECTING) return;
    c->not_found = false;
    c->idle_drop = false;
    go(c, OC_UP, now);
}

void oc_fail(obd_conn_t *c, int64_t now)
{
    if (c->st == OC_OFF) return;
    if (c->st == OC_WAIT && c->idle_drop) return;   // 主动断开的断开事件：已经在长等待里
    if (c->fails < 255) c->fails++;
    wait(c, oc_backoff_ms(c->fails), now);
}

void oc_live(obd_conn_t *c)
{
    c->fails = 0;
}

void oc_idle_drop(obd_conn_t *c, int64_t now)
{
    if (c->st == OC_OFF) return;
    c->idle_drop = true;
    c->fails = 0;
    wait(c, OC_IDLE_WAIT_MS, now);
}

void oc_search(obd_conn_t *c, int64_t now)
{
    if (c->st == OC_OFF) return;
    c->fails = 0;
    c->not_found = false;
    c->idle_drop = false;
    go(c, OC_SCAN, now);
}

void oc_tick(obd_conn_t *c, int64_t now)
{
    if (c->st == OC_SCAN && now - c->since >= OC_SCAN_WINDOW_MS) {
        c->not_found = true;
        if (c->fails < 255) c->fails++;
        wait(c, oc_backoff_ms(c->fails), now);
    } else if (c->st == OC_WAIT && now >= c->until) {
        c->idle_drop = false;
        go(c, OC_SCAN, now);
    }
}
