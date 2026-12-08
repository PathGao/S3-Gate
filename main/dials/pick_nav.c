#include "pick_nav.h"
#include "dial_codes.h"
#include <stdlib.h>
#include <string.h>

void pick_tab_codes(pick_tab_t *t, int mode)
{
    memset(t, 0, sizeof *t);
    int n = 0;
    for (int g = 0; g < dial_group_count(mode) && t->ng < PICK_MAX_G; g++) {
        int k = dial_group_size(mode, g);
        if (k <= 0 || n + k > PICK_MAX_N) continue;
        t->name[t->ng] = dial_group_name(mode, g);
        t->start[t->ng] = (unsigned char)n;
        for (int i = 0; i < k; i++) t->dial[n++] = (unsigned char)dial_group_at(mode, g, i);
        t->ng++;
    }
    t->start[t->ng] = (unsigned char)n;
}

void pick_tab_flat(pick_tab_t *t, const char *name, const unsigned char *dials, int n)
{
    memset(t, 0, sizeof *t);
    if (n > PICK_MAX_N) n = PICK_MAX_N;
    if (n <= 0) return;
    memcpy(t->dial, dials, (size_t)n);
    t->name[0] = name;
    t->start[1] = (unsigned char)n;
    t->ng = 1;
}

int pick_size(const pick_tab_t *t, int g)
{
    if (g < 0 || g >= t->ng) return 0;
    return t->start[g + 1] - t->start[g];
}

int pick_dial(const pick_tab_t *t, pick_pos_t p)
{
    if (p.i < 0 || p.i >= pick_size(t, p.g)) return -1;
    return t->dial[t->start[p.g] + p.i];
}

pick_pos_t pick_start(const pick_tab_t *t, int dial)
{
    for (int g = 0; g < t->ng; g++)
        for (int i = 0; i < pick_size(t, g); i++)
            if (t->dial[t->start[g] + i] == dial) return (pick_pos_t){g, i};
    return (pick_pos_t){0, 0};
}

bool pick_can(const pick_tab_t *t, pick_pos_t p, int dg, int di)
{
    if (dg) return p.g + dg >= 0 && p.g + dg < t->ng;
    return p.i + di >= 0 && p.i + di < pick_size(t, p.g);
}

pick_pos_t pick_step(const pick_tab_t *t, pick_pos_t p, int dg, int di, const unsigned char *mem)
{
    if (!pick_can(t, p, dg, di)) return p;
    if (dg) {
        int g = p.g + dg;
        int i = mem ? mem[g] : 0;
        if (i >= pick_size(t, g)) i = 0;
        return (pick_pos_t){g, i};
    }
    return (pick_pos_t){p.g, p.i + di};
}

int pick_flip(int off, int v, int page, bool can_next, bool can_prev)
{
    int dir = off < 0 ? 1 : off > 0 ? -1 : 0;   // 手指往左拖 = 下一个
    if (!dir || (dir > 0 && !can_next) || (dir < 0 && !can_prev)) return 0;
    bool back = (off < 0 && v >= PICK_FLICK_V) || (off > 0 && v <= -PICK_FLICK_V);   // 松手前往回甩：不翻
    if (back) return 0;
    if (abs(off) * PICK_FLIP_FRAC >= page) return dir;
    bool flick = abs(off) >= PICK_FLICK_PX && abs(v) >= PICK_FLICK_V;
    return flick ? dir : 0;
}

int pick_follow(int off, int page, bool can_next, bool can_prev)
{
    bool open = off < 0 ? can_next : can_prev;
    if (open) {   // 最多拖一整页
        if (off > page) return page;
        if (off < -page) return -page;
        return off;
    }
    int r = off / PICK_RUBBER;
    if (r > page / 4) r = page / 4;
    if (r < -page / 4) r = -page / 4;
    return r;
}

int pick_pal_next(int cur, int n)
{
    if (n < 2) return cur;
    return cur < 0 || cur >= n - 1 ? 0 : cur + 1;
}

int pick_pal_seg(int n)
{
    if (n < 1) return 0;
    int w = PICK_PAL_SEG_ALL / n;
    return w < PICK_PAL_SEG_MIN ? PICK_PAL_SEG_MIN : w > PICK_PAL_SEG_MAX ? PICK_PAL_SEG_MAX : w;
}

int pick_pal_dot_at(int dx, int n)
{
    if (n < 2) return -1;
    int seg = pick_pal_seg(n), half = seg * n / 2;
    if (dx < -half || dx >= seg * n - half) return -1;
    return (dx + half) / seg;
}
