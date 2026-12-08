// 主机上跑：cc -I main -I main/dials test/test_dial_list.c main/dials/dial_list.c main/dials/pick_nav.c main/dials/dial_codes.c -o /tmp/t && /tmp/t
// 表盘列表（main/dials/dial_list.c）：用户定的列表怎么清洗、默认列表不放 Beta、当前表盘被取消时切到哪、
// 左右滑怎么在列表里转、选择页怎么分段、#SL 分片怎么拼。
#include <stdio.h>
#include <string.h>
#include "check.h"
#include "dial_codes.h"
#include "dial_list.h"
#include "pick_nav.h"

static int find(int mode, const char *want)
{
    for (int d = 0; d < 128; d++) {
        const dial_code_t *c = dial_code_get(mode, d);
        if (!c) break;
        if (strcmp(c->code, want) == 0) return d;
    }
    return -1;
}

static const char *code(int mode, int d)
{
    const dial_code_t *c = dial_code_get(mode, d);
    return c ? c->code : "?";
}

#define D(m, c) ((unsigned char)find(m, c))

static void test_default(void)
{
    unsigned char l[DLIST_MAX];
    // 汽车：70 个主表盘里 16 个 Beta，默认 54 个，不含 C10（胎压）、C58（隐藏）
    int n = dlist_default(2, l);
    CHECK_EQ(n, 54);
    CHECK(!dlist_has(l, n, find(2, "C10")));
    CHECK(!dlist_has(l, n, find(2, "C58")));
    CHECK(strcmp(code(2, l[0]), "C01") == 0);
    for (int i = 0; i < n; i++) CHECK(!dial_beta(2, l[i]));
    // 摩托：圈 15 个（含天气、音乐两个侧页）去掉 M09–M13 五个 Beta，侧页还在
    n = dlist_default(0, l);
    CHECK_EQ(n, 10);
    CHECK(dlist_has(l, n, find(0, "M14")) && dlist_has(l, n, find(0, "M15")));
    CHECK(!dlist_has(l, n, find(0, "M10")));
    // 自行车：B07 是 Beta（B01 B02 2026-12-08 转正），默认第一个是 B01
    n = dlist_default(1, l);
    CHECK_EQ(n, 8);
    CHECK(strcmp(code(1, l[0]), "B01") == 0);
}

static void test_clean(void)
{
    unsigned char out[DLIST_MAX];
    // 空列表、只有侧页：= 用默认（返回 0）
    CHECK_EQ(dlist_clean(0, NULL, 0, out), 0);
    unsigned char side[] = {D(0, "M14"), D(0, "M15")};
    CHECK_EQ(dlist_clean(0, side, 2, out), 0);
    // 未知编号（越界）、隐藏表盘（C58）、重复：去掉
    unsigned char in[] = {D(2, "C05"), 200, D(2, "C58"), D(2, "C05"), 71, D(2, "C10")};
    int n = dlist_clean(2, in, 6, out);
    CHECK_EQ(n, 2);
    CHECK(strcmp(code(2, out[0]), "C05") == 0);
    CHECK(strcmp(code(2, out[1]), "C10") == 0);   // 用户勾上的 Beta 照常显示
    // 全部取消（只剩不认识的）：= 用默认
    unsigned char bad[] = {200, 201, D(2, "C58")};
    CHECK_EQ(dlist_clean(2, bad, 3, out), 0);
    unsigned char eff[DLIST_MAX];
    CHECK_EQ(dlist_eff(2, bad, 3, eff), 54);
    CHECK_EQ(dlist_eff(2, in, 6, eff), 2);
}

static void test_keep_step(void)
{
    unsigned char l[] = {D(0, "M03"), D(0, "M14"), D(0, "M01")};
    // 当前表盘还在：不动；被取消了：切到列表里第一个主表盘；侧页不算「当前表盘」
    CHECK_EQ(dlist_keep(0, l, 3, find(0, "M01")), find(0, "M01"));
    CHECK_EQ(dlist_keep(0, l, 3, find(0, "M02")), find(0, "M03"));
    CHECK_EQ(dlist_keep(0, l, 3, find(0, "M14")), find(0, "M03"));
    CHECK_EQ(dlist_keep(0, l, 3, -1), find(0, "M03"));
    // 当前是 Beta、默认列表里没有它：切到默认列表第一个（O2）
    unsigned char def[DLIST_MAX];
    int dn = dlist_default(1, def);
    CHECK(strcmp(code(1, dlist_keep(1, def, dn, find(1, "B07"))), "B01") == 0);
    // 左右滑：按列表顺序，首尾相接，侧页也在圈里
    CHECK_EQ(dlist_step(l, 3, find(0, "M03"), 1), find(0, "M14"));
    CHECK_EQ(dlist_step(l, 3, find(0, "M01"), 1), find(0, "M03"));
    CHECK_EQ(dlist_step(l, 3, find(0, "M03"), -1), find(0, "M01"));
    // 不在列表里：往后第一个、往前最后一个
    CHECK_EQ(dlist_step(l, 3, find(0, "M02"), 1), find(0, "M03"));
    CHECK_EQ(dlist_step(l, 3, find(0, "M02"), -1), find(0, "M01"));
    CHECK_EQ(dlist_step(l, 0, 0, 1), -1);
    unsigned char one[] = {D(0, "M01")};
    CHECK_EQ(dlist_step(one, 1, find(0, "M01"), 1), find(0, "M01"));
}

static void test_pick_tab(void)
{
    pick_tab_t t;
    unsigned char l[DLIST_MAX];
    // 默认列表：和以前一样按类，只是少了 Beta。汽车「车速大字」13 个里 C06 C07 C10 C11 C12 是 Beta
    int n = dlist_default(2, l);
    dlist_pick_tab(&t, 2, l, n, false, "汽车");
    CHECK_EQ(t.ng, 10);
    CHECK(strcmp(t.name[0], "车速大字") == 0);
    CHECK_EQ(pick_size(&t, 0), 8);
    int sum = 0;
    for (int g = 0; g < t.ng; g++) sum += pick_size(&t, g);
    CHECK_EQ(sum, 54);
    // 自行车默认：B08 骑行汇总仍在最后一类（按类，不按编号）
    n = dlist_default(1, l);
    dlist_pick_tab(&t, 1, l, n, false, "自行车");
    CHECK(strcmp(t.name[t.ng - 1], "骑行汇总") == 0);
    // 用户顺序：C40（时钟）、C01 C02（车速大字）、C41（时钟）→ 三段，翻下来正好是这个顺序；侧页不进选择页
    unsigned char u[] = {D(2, "C40"), D(2, "C01"), D(2, "C02"), D(2, "C41")};
    dlist_pick_tab(&t, 2, u, 4, true, "汽车");
    CHECK_EQ(t.ng, 3);
    CHECK(strcmp(t.name[0], "时钟") == 0 && strcmp(t.name[1], "车速大字") == 0 && strcmp(t.name[2], "时钟") == 0);
    CHECK_EQ(pick_size(&t, 1), 2);
    CHECK_EQ(pick_dial(&t, (pick_pos_t){1, 1}), find(2, "C02"));
    unsigned char m[] = {D(0, "M14"), D(0, "M02"), D(0, "M15"), D(0, "M03")};
    dlist_pick_tab(&t, 0, m, 4, true, "摩托");
    CHECK_EQ(t.ng, 1);   // M02 M03 同一类，中间的侧页不断段
    CHECK_EQ(pick_size(&t, 0), 2);
    // 段数超过 16：整份一段，用模式名
    unsigned char z[DLIST_MAX];
    int k = 0;
    const char *alt[] = {"C01", "C14", "C02", "C15", "C03", "C16", "C04", "C17", "C05", "C18",
                         "C06", "C19", "C07", "C20", "C08", "C21", "C09", "C22"};
    for (int i = 0; i < 18; i++) z[k++] = D(2, alt[i]);
    dlist_pick_tab(&t, 2, z, k, true, "汽车");
    CHECK_EQ(t.ng, 1);
    CHECK(strcmp(t.name[0], "汽车") == 0);
    CHECK_EQ(pick_size(&t, 0), 18);
    CHECK_EQ(pick_dial(&t, (pick_pos_t){0, 17}), find(2, "C22"));
    // 只有侧页：没有段
    unsigned char so[] = {D(0, "M14")};
    dlist_pick_tab(&t, 0, so, 1, true, "摩托");
    CHECK_EQ(t.ng, 0);
}

static void test_rx(void)
{
    dlist_rx_t r;
    dlist_rx_reset(&r);
    unsigned char a[40], b[30];
    for (int i = 0; i < 40; i++) a[i] = (unsigned char)i;
    for (int i = 0; i < 30; i++) b[i] = (unsigned char)(40 + i);
    CHECK_EQ(dlist_rx_feed(&r, 70, 0, a, 32), 0);
    CHECK_EQ(dlist_rx_feed(&r, 70, 32, a + 32, 8), 0);
    CHECK_EQ(dlist_rx_feed(&r, 70, 40, b, 30), 1);
    CHECK_EQ(r.d[69], 69);
    // 丢了一片：作废；之后从 0 重新开始照收
    CHECK_EQ(dlist_rx_feed(&r, 70, 0, a, 32), 0);
    CHECK_EQ(dlist_rx_feed(&r, 70, 40, b, 30), -1);
    CHECK_EQ(dlist_rx_feed(&r, 70, 40, b, 30), -1);
    CHECK_EQ(dlist_rx_feed(&r, 3, 0, a, 3), 1);
    // 总数变了、越界：作废
    CHECK_EQ(dlist_rx_feed(&r, 70, 0, a, 32), 0);
    CHECK_EQ(dlist_rx_feed(&r, 69, 32, a, 8), -1);
    CHECK_EQ(dlist_rx_feed(&r, 2, 0, a, 3), -1);
    CHECK_EQ(dlist_rx_feed(&r, 0, 0, a, 0), -1);
}

int main(void)
{
    RUN(test_default);
    RUN(test_clean);
    RUN(test_keep_step);
    RUN(test_pick_tab);
    RUN(test_rx);
    return DONE();
}
