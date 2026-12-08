#include "dial_list.h"
#include "dial_codes.h"
#include "pick_nav.h"
#include <string.h>

static bool in_ring(int mode, int d)
{
    for (int i = 0; i < dial_ring_count(mode); i++)
        if (dial_ring_at(mode, i) == d) return true;
    return false;
}

static bool is_main(int mode, int d) { return dial_main_pos(mode, d) >= 0; }

bool dlist_has(const unsigned char *l, int n, int dial)
{
    for (int i = 0; i < n; i++)
        if (l[i] == dial) return true;
    return false;
}

int dlist_first_main(int mode, const unsigned char *l, int n)
{
    for (int i = 0; i < n; i++)
        if (is_main(mode, l[i])) return l[i];
    return -1;
}

int dlist_clean(int mode, const unsigned char *in, int n, unsigned char *out)
{
    int k = 0;
    for (int i = 0; i < n && k < DLIST_MAX; i++)
        if (in_ring(mode, in[i]) && !dlist_has(out, k, in[i])) out[k++] = in[i];
    return dlist_first_main(mode, out, k) >= 0 ? k : 0;
}

int dlist_default(int mode, unsigned char *out)
{
    int k = 0, rn = dial_ring_count(mode);
    for (int i = 0; i < rn && k < DLIST_MAX; i++) {
        int d = dial_ring_at(mode, i);
        if (!dial_beta(mode, d)) out[k++] = (unsigned char)d;
    }
    if (dlist_first_main(mode, out, k) >= 0) return k;
    k = 0;
    for (int i = 0; i < rn && k < DLIST_MAX; i++) out[k++] = (unsigned char)dial_ring_at(mode, i);
    return k;
}

int dlist_eff(int mode, const unsigned char *user, int un, unsigned char *out)
{
    int k = user && un > 0 ? dlist_clean(mode, user, un, out) : 0;
    return k > 0 ? k : dlist_default(mode, out);
}

int dlist_keep(int mode, const unsigned char *l, int n, int dial)
{
    if (dial >= 0 && is_main(mode, dial) && dlist_has(l, n, dial)) return dial;
    return dlist_first_main(mode, l, n);
}

int dlist_step(const unsigned char *l, int n, int dial, int dir)
{
    if (n <= 0) return -1;
    int s = dir < 0 ? -1 : 1;
    for (int i = 0; i < n; i++)
        if (l[i] == dial) return l[((i + s) % n + n) % n];
    return s > 0 ? l[0] : l[n - 1];
}

// 主表盘在编号表里属于第几类，找不到 -1
static int group_of(int mode, int d)
{
    for (int g = 0; g < dial_group_count(mode); g++)
        for (int i = 0; i < dial_group_size(mode, g); i++)
            if (dial_group_at(mode, g, i) == d) return g;
    return -1;
}

void dlist_pick_tab(pick_tab_t *t, int mode, const unsigned char *l, int n, bool custom, const char *flat_name)
{
    memset(t, 0, sizeof *t);
    int k = 0;
    if (!custom) {
        for (int g = 0; g < dial_group_count(mode) && t->ng < PICK_MAX_G; g++) {
            int s = k;
            for (int i = 0; i < n && k < PICK_MAX_N; i++)
                if (is_main(mode, l[i]) && group_of(mode, l[i]) == g) t->dial[k++] = l[i];
            if (k == s) continue;
            t->name[t->ng] = dial_group_name(mode, g);
            t->start[t->ng++] = (unsigned char)s;
        }
    } else {
        int last = -2;
        bool over = false;
        for (int i = 0; i < n && k < PICK_MAX_N; i++) {
            if (!is_main(mode, l[i])) continue;
            int g = group_of(mode, l[i]);
            if (g != last) {
                if (t->ng == PICK_MAX_G) {
                    over = true;
                    break;
                }
                t->name[t->ng] = dial_group_name(mode, g);
                t->start[t->ng++] = (unsigned char)k;
                last = g;
            }
            t->dial[k++] = l[i];
        }
        if (over) {   // 段太多：整份一段
            k = 0;
            for (int i = 0; i < n && k < PICK_MAX_N; i++)
                if (is_main(mode, l[i])) t->dial[k++] = l[i];
            t->ng = k > 0;
            t->name[0] = flat_name;
            t->start[0] = 0;
        }
    }
    // 编号表里没有类的主表盘（tools/try_dial.sh 只登记一个时）：整份一段
    if (t->ng == 0) {
        for (int i = 0; i < n && k < PICK_MAX_N; i++)
            if (is_main(mode, l[i])) t->dial[k++] = l[i];
        t->ng = k > 0;
        t->name[0] = flat_name;
    }
    t->start[t->ng] = (unsigned char)k;
}

void dlist_rx_reset(dlist_rx_t *r)
{
    r->total = -1;
    r->got = 0;
}

int dlist_rx_feed(dlist_rx_t *r, int total, int off, const unsigned char *d, int n)
{
    if (total < 1 || total > DLIST_MAX || off < 0 || n < 1 || off + n > total) {
        dlist_rx_reset(r);
        return -1;
    }
    if (off == 0) {
        r->total = total;
        r->got = 0;
    }
    if (r->total != total || off != r->got) {
        dlist_rx_reset(r);
        return -1;
    }
    memcpy(r->d + off, d, (size_t)n);
    r->got += n;
    if (r->got < total) return 0;
    r->total = -1;   // 收齐了：下一份从 off = 0 重新开始
    r->got = total;
    return 1;
}
