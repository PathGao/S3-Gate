#include "autopage.h"

bool autopage_may(bool menu_open, bool popup, int64_t now_ms, int64_t touch_ms)
{
    return !menu_open && !popup && (touch_ms <= 0 || now_ms - touch_ms >= AUTOPAGE_TOUCH_MS);
}

void autopage_climb_reset(autopage_climb_t *c)
{
    c->prev = 0;
    c->armed = c->back = false;
    c->ret = -1;
    c->summit_ms = 0;
}

void autopage_climb_manual(autopage_climb_t *c)
{
    c->armed = c->back = false;
    c->ret = -1;
}

int autopage_climb_step(autopage_climb_t *c, uint8_t st, int64_t now, bool bike, int cur, int climb, bool main,
                        bool may, int *to)
{
    uint8_t prev = c->prev;
    c->prev = st;
    if (!bike || climb < 0) {
        autopage_climb_manual(c);
        return AUTOPAGE_NONE;
    }
    if (st == 2 && prev != 2 && prev != 3) {   // 坡起点
        c->armed = true;
        c->back = false;
    }
    if (st != 2) c->armed = false;              // 没赶上就过了坡（登顶或结束）：不再切过去
    if (c->armed && cur == climb) c->armed = false;   // 本来就在爬坡页
    if (c->armed && may && main) {
        c->armed = false;
        c->ret = cur;
        *to = climb;
        return AUTOPAGE_TO_CLIMB;
    }
    if (st == 3 && prev != 3) c->summit_ms = now;
    if ((st == 0 && prev != 0) || (st == 3 && now - c->summit_ms >= AUTOPAGE_SUMMIT_MS)) c->back = c->ret >= 0;
    if (c->back && cur != climb) autopage_climb_manual(c);   // 人已经从爬坡页走开了
    if (c->back && may) {
        *to = c->ret;
        autopage_climb_manual(c);
        return AUTOPAGE_BACK;
    }
    return AUTOPAGE_NONE;
}

bool autopage_side_return(int side, bool nav, bool near_turn, int64_t on_ms, bool may)
{
    if (!may) return false;
    if (side == 2) return nav && (on_ms > 15000 || near_turn);   // DIAL_WEATHER
    if (side == 1) return near_turn && on_ms > 3000;             // DIAL_MUSIC
    return false;
}
