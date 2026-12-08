// 主机上跑：cc -I main -I main/dials test/test_pick_nav.c main/dials/pick_nav.c main/dials/dial_codes.c -lm -o /tmp/t && /tmp/t
// 表盘选择页的两层翻页（main/dials/pick_nav.c）：分类来自 tools/dial_codes.json 的 groups，上下换类、左右在类里翻，
// 到头回弹不循环；默认停在当前表盘；松手按距离、速度决定翻不翻。
#include <stdio.h>
#include <string.h>
#include "check.h"
#include "dial_codes.h"
#include "pick_nav.h"

static int find(int mode, const char *want)
{
    for (int d = 0; d < 100; d++) {
        const dial_code_t *c = dial_code_get(mode, d);
        if (!c) break;
        if (strcmp(c->code, want) == 0) return d;
    }
    return -1;
}

static const char *code_at(const pick_tab_t *t, pick_pos_t p, int mode)
{
    const dial_code_t *c = dial_code_get(mode, pick_dial(t, p));
    return c ? c->code : "?";
}

static void test_groups(void)
{
    pick_tab_t t;
    // 汽车 10 类，合起来 70 个（C58 并进 C59，选择页里没有它），每个主表盘恰好出现一次
    pick_tab_codes(&t, 2);
    CHECK_EQ(t.ng, 10);
    CHECK(strcmp(t.name[0], "车速大字") == 0);
    CHECK(strcmp(t.name[3], "时钟") == 0);
    CHECK_EQ(pick_size(&t, 0), 13);
    CHECK_EQ(pick_size(&t, 1), 14);
    int sum = 0, seen[128] = {0};
    for (int g = 0; g < t.ng; g++)
        for (int i = 0; i < pick_size(&t, g); i++) {
            int d = pick_dial(&t, (pick_pos_t){g, i});
            CHECK(d >= 0 && d < 128);
            if (d >= 0 && d < 128) seen[d]++;
            sum++;
        }
    CHECK_EQ(sum, 70);
    int c58 = find(2, "C58");
    for (int d = 0; d < 71; d++) CHECK_EQ(seen[d], d == c58 ? 0 : 1);
    // 类里按编号排：车速大字第一个是 C01，第二类第一个接着编号
    CHECK(strcmp(code_at(&t, (pick_pos_t){0, 0}, 2), "C01") == 0);
    CHECK(strcmp(code_at(&t, (pick_pos_t){0, 12}, 2), "C13") == 0);
    CHECK(strcmp(code_at(&t, (pick_pos_t){1, 0}, 2), "C14") == 0);

    // 摩托：侧页那类（天气、音乐）不进选择页，5 类 13 个
    pick_tab_codes(&t, 0);
    CHECK_EQ(t.ng, 5);
    sum = 0;
    for (int g = 0; g < t.ng; g++) sum += pick_size(&t, g);
    CHECK_EQ(sum, 13);
    CHECK_EQ(pick_start(&t, find(0, "M14")).g, 0);   // 侧页：停在第一类第一个
    CHECK_EQ(pick_start(&t, find(0, "M14")).i, 0);

    // 自行车：B09 编号在 B08 后面，但归「图表训练」，跟 B05–B07 一类
    pick_tab_codes(&t, 1);
    CHECK_EQ(t.ng, 4);
    pick_pos_t p = pick_start(&t, find(1, "B09"));
    CHECK(strcmp(t.name[p.g], "图表训练") == 0);
    CHECK_EQ(p.i, 3);
    CHECK_EQ(pick_size(&t, p.g), 4);

    // 越界
    CHECK_EQ(pick_size(&t, -1), 0);
    CHECK_EQ(pick_size(&t, t.ng), 0);
    CHECK_EQ(pick_dial(&t, (pick_pos_t){0, 99}), -1);
    pick_tab_codes(&t, 3);
    CHECK_EQ(t.ng, 0);
}

static void test_start(void)
{
    pick_tab_t t;
    pick_tab_codes(&t, 2);
    // 默认停在当前表盘：每个主表盘都能找回自己
    for (int d = 0; d < 71; d++)
        if (d != find(2, "C58")) CHECK_EQ(pick_dial(&t, pick_start(&t, d)), d);
    pick_pos_t p = pick_start(&t, find(2, "C21"));
    CHECK_EQ(p.g, 1);   // 指针刻度盘 C14–C27
    CHECK_EQ(p.i, 7);
    CHECK_EQ(pick_start(&t, -1).g, 0);
    CHECK_EQ(pick_start(&t, 200).i, 0);
}

static void test_step(void)
{
    pick_tab_t t;
    pick_tab_codes(&t, 2);
    unsigned char mem[PICK_MAX_G] = {0};
    pick_pos_t p = pick_start(&t, find(2, "C01"));
    // 左右：到头回弹，不循环
    CHECK(!pick_can(&t, p, 0, -1));
    CHECK(pick_can(&t, p, 0, 1));
    pick_pos_t q = pick_step(&t, p, 0, -1, mem);
    CHECK_EQ(q.g, p.g);
    CHECK_EQ(q.i, p.i);
    q = pick_step(&t, p, 0, 1, mem);
    CHECK(strcmp(code_at(&t, q, 2), "C02") == 0);
    pick_pos_t last = {0, pick_size(&t, 0) - 1};
    CHECK(!pick_can(&t, last, 0, 1));
    // 上下：第一类往上、最后一类往下都不动
    CHECK(!pick_can(&t, p, -1, 0));
    CHECK(!pick_can(&t, (pick_pos_t){t.ng - 1, 0}, 1, 0));
    // 换类落在那类记住的位置，没记过是第 0 个，记的越界也回第 0 个
    q = pick_step(&t, (pick_pos_t){0, 5}, 1, 0, mem);
    CHECK_EQ(q.g, 1);
    CHECK_EQ(q.i, 0);
    mem[1] = 7;
    q = pick_step(&t, (pick_pos_t){0, 5}, 1, 0, mem);
    CHECK_EQ(q.i, 7);
    mem[2] = 200;
    q = pick_step(&t, (pick_pos_t){1, 0}, 1, 0, mem);
    CHECK_EQ(q.g, 2);
    CHECK_EQ(q.i, 0);
    q = pick_step(&t, (pick_pos_t){3, 4}, -1, 0, NULL);
    CHECK_EQ(q.g, 2);
    CHECK_EQ(q.i, 0);
    // 一个一个往下走完全部类、往右走完类里每个，正好覆盖 70 个
    int n = 0;
    for (pick_pos_t a = {0, 0};; a = pick_step(&t, a, 1, 0, NULL)) {
        for (pick_pos_t b = a;; b = pick_step(&t, b, 0, 1, NULL)) {
            n++;
            if (!pick_can(&t, b, 0, 1)) break;
        }
        if (!pick_can(&t, a, 1, 0)) break;
    }
    CHECK_EQ(n, 70);
}

static void test_flat(void)
{
    pick_tab_t t;
    static const unsigned char d[] = {4, 2, 9};
    pick_tab_flat(&t, "摩托", d, 3);
    CHECK_EQ(t.ng, 1);
    CHECK_EQ(pick_size(&t, 0), 3);
    CHECK_EQ(pick_dial(&t, pick_start(&t, 9)), 9);
    CHECK_EQ(pick_start(&t, 9).i, 2);
    CHECK(!pick_can(&t, (pick_pos_t){0, 0}, 1, 0));
    pick_tab_flat(&t, "x", d, 0);
    CHECK_EQ(t.ng, 0);
}

static void test_flip(void)
{
    const int P = 212;
    // 慢慢拖：过 1/3 页翻，不到弹回
    CHECK_EQ(pick_flip(-71, 0, P, true, true), 1);    // 手指往左 71 px（≥ 212/3）→ 下一个
    CHECK_EQ(pick_flip(-70, 0, P, true, true), 0);
    CHECK_EQ(pick_flip(80, 0, P, true, true), -1);
    // 快甩：距离 ≥ 24 px、速度 ≥ 350 px/s 同向就翻
    CHECK_EQ(pick_flip(-30, -500, P, true, true), 1);
    CHECK_EQ(pick_flip(30, 500, P, true, true), -1);
    CHECK_EQ(pick_flip(-20, -900, P, true, true), 0);  // 太短：可能只是点歪了
    CHECK_EQ(pick_flip(-30, -300, P, true, true), 0);  // 太慢
    // 拖过 1/3 但松手前往回甩：弹回
    CHECK_EQ(pick_flip(-120, 400, P, true, true), 0);
    CHECK_EQ(pick_flip(120, -400, P, true, true), 0);
    // 到头：那边没有页就不翻
    CHECK_EQ(pick_flip(-150, -800, P, false, true), 0);
    CHECK_EQ(pick_flip(150, 800, P, true, false), 0);
    CHECK_EQ(pick_flip(0, 900, P, true, true), 0);
    // 点按（移动 < 36 px、没速度）永远不翻页
    for (int off = -35; off <= 35; off++) CHECK_EQ(pick_flip(off, 0, P, true, true), 0);

    // 跟手：有页时 1:1，最多一页；到头 1/3，最多 1/4 页
    CHECK_EQ(pick_follow(-100, P, true, true), -100);
    CHECK_EQ(pick_follow(-300, P, true, true), -P);
    CHECK_EQ(pick_follow(-90, P, false, true), -30);
    CHECK_EQ(pick_follow(-600, P, false, true), -P / 4);
    CHECK_EQ(pick_follow(90, P, true, false), 30);
    CHECK_EQ(pick_follow(90, P, false, true), 90);
}

// 选择页底部的配色：点胶囊换下一套（到头回第一套），点圆点直接跳；热区大小和位置
static void test_palette(void)
{
    // 下一套：0→1→2→0；11 套 10→0；越界从第一套起；只有一套不动
    CHECK_EQ(pick_pal_next(0, 3), 1);
    CHECK_EQ(pick_pal_next(2, 3), 0);
    CHECK_EQ(pick_pal_next(10, 11), 0);
    CHECK_EQ(pick_pal_next(7, 3), 0);
    CHECK_EQ(pick_pal_next(-1, 3), 0);
    CHECK_EQ(pick_pal_next(0, 1), 0);
    int p = 4;
    for (int k = 0; k < 11; k++) p = pick_pal_next(p, 11);
    CHECK_EQ(p, 4);   // 点 11 下转一圈回来

    // 每段宽度：套数少时最多 60，11 套也不小于 32
    CHECK_EQ(pick_pal_seg(2), PICK_PAL_SEG_MAX);
    CHECK_EQ(pick_pal_seg(3), PICK_PAL_SEG_MAX);
    CHECK_EQ(pick_pal_seg(11), 32);
    for (int n = 2; n <= 11; n++) {
        CHECK(pick_pal_seg(n) >= 32);
        CHECK(pick_pal_seg(n) * n <= 2 * 209);   // y 336 处圆宽 2·209，整排在圆里
        // 每段都点得到、按顺序、互不重叠，两头之外不算
        int seg = pick_pal_seg(n), half = seg * n / 2, last = -1;
        for (int dx = -half; dx < seg * n - half; dx++) {
            int k = pick_pal_dot_at(dx, n);
            CHECK(k == last || k == last + 1);
            last = k;
        }
        CHECK_EQ(last, n - 1);
        CHECK_EQ(pick_pal_dot_at(-half - 1, n), -1);
        CHECK_EQ(pick_pal_dot_at(seg * n - half, n), -1);
        CHECK_EQ(pick_pal_dot_at(-half, n), 0);
    }
    CHECK_EQ(pick_pal_dot_at(0, 1), -1);
    // 3 套：中间那段正对中线
    CHECK_EQ(pick_pal_dot_at(0, 3), 1);
    CHECK_EQ(pick_pal_dot_at(-31, 3), 0);
    CHECK_EQ(pick_pal_dot_at(31, 3), 2);

    // 胶囊：至少 150×44，外扩 12 后热区高 ≥ 68，在圆里
    CHECK(PICK_PAL_CAP_W >= 150);
    CHECK(PICK_PAL_CAP_H >= 44);
    CHECK(PICK_PAL_HIT_Y1 - PICK_PAL_HIT_Y0 >= 68);
    CHECK(PICK_PAL_HIT_Y0 >= PICK_PAL_DOTS_Y0 + 28);   // 圆点那排热区在上面，不重叠
    {
        double dy = PICK_PAL_HIT_Y1 - 233.0;
        CHECK(PICK_PAL_HIT_HW * PICK_PAL_HIT_HW + dy * dy <= 233.0 * 233.0);   // 热区下面两个角在圆里
    }
    // 底边分页点最高的一个（最大一类 14 个，在两头）的上沿离胶囊热区 ≥ 10 px
    {
        double a = (90.0 - (PICK_IDX_MAX - 1) * PICK_IDX_DEG / 2.0) * 3.14159265 / 180.0;
        double top = 233.0 + PICK_PG_R * sin(a) - 8;   // 当前点半径 6 + 黑边 2
        CHECK(top - PICK_PAL_HIT_Y1 >= 10);
    }
}

int main(void)
{
    RUN(test_palette);
    RUN(test_groups);
    RUN(test_start);
    RUN(test_step);
    RUN(test_flat);
    RUN(test_flip);
    return DONE();
}
