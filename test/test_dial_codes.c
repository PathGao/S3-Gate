// 主机上跑：cc -I main -I main/dials test/test_dial_codes.c main/dials/dial_codes.c -o /tmp/t && /tmp/t
// tools/gen_dial_codes.py 生成的顺序表（docs/operation-logic.md 3.1「翻页顺序」）：选择页和表盘上左右滑都按编号走，
// 侧页（天气 M14、音乐 M15）挂在 M01 两边。改了 tools/dial_codes.json 或 registry.c 重新生成后跑这个。
#include <stdio.h>
#include <string.h>
#include "check.h"
#include "dial_codes.h"

// 注册下标 → 编号
static const char *code(int mode, int dial)
{
    const dial_code_t *c = dial_code_get(mode, dial);
    return c ? c->code : "?";
}

static int find(int mode, const char *want)
{
    for (int d = 0; d < 100; d++) {
        const dial_code_t *c = dial_code_get(mode, d);
        if (!c) break;
        if (strcmp(c->code, want) == 0) return d;
    }
    return -1;
}

static void test_main_order(void)
{
    static const char sid[3] = {'M', 'B', 'C'};
    static const int count[3] = {15, 9, 70};   // 摩托 17 个里两个侧页（M14、M15）；汽车 71 个里 C58 并进了 C59（hidden）
    for (int m = 0; m < 3; m++) {
        CHECK_EQ(dial_main_count(m), count[m]);
        for (int p = 0; p < dial_main_count(m); p++) {
            char want[8];
            // 第 p 个就是编号 p+1；汽车 C58 之后往后挪一个，摩托 M13 之后跳过两个侧页（M16、M17）
            int n = m == 2 && p >= 57 ? p + 2 : m == 0 && p >= 13 ? p + 3 : p + 1;
            snprintf(want, sizeof want, "%c%02d", sid[m], n);
            CHECK(strcmp(code(m, dial_main_at(m, p)), want) == 0);
            CHECK_EQ(dial_main_pos(m, dial_main_at(m, p)), p);
        }
        CHECK_EQ(dial_main_at(m, -1), -1);
        CHECK_EQ(dial_main_at(m, count[m]), -1);
    }
    // 汽车 C21：选择页顶部「21 / 70」
    int c21 = find(2, "C21");
    CHECK(c21 >= 0);
    CHECK_EQ(dial_main_pos(2, c21) + 1, 21);
    // 侧页不在主表盘顺序里
    CHECK_EQ(dial_main_pos(0, find(0, "M14")), -1);
    CHECK_EQ(dial_main_pos(0, find(0, "M15")), -1);
    CHECK_EQ(dial_main_count(3), 0);
}

static void test_ring(void)
{
    // 汽车：左滑（+1）C01 → C02，右滑（-1）C01 → C71（绕回）
    CHECK(strcmp(code(2, dial_ring_step(2, find(2, "C01"), 1)), "C02") == 0);
    CHECK(strcmp(code(2, dial_ring_step(2, find(2, "C01"), -1)), "C71") == 0);
    CHECK(strcmp(code(2, dial_ring_step(2, find(2, "C20"), 1)), "C21") == 0);
    // 摩托：M01 左滑到天气、右滑到音乐（和改之前一样），天气再左滑 M02，音乐再右滑到最后一个主表盘 M17
    CHECK(strcmp(code(0, dial_ring_step(0, find(0, "M01"), 1)), "M14") == 0);
    CHECK(strcmp(code(0, dial_ring_step(0, find(0, "M01"), -1)), "M15") == 0);
    CHECK(strcmp(code(0, dial_ring_step(0, find(0, "M14"), 1)), "M02") == 0);
    CHECK(strcmp(code(0, dial_ring_step(0, find(0, "M14"), -1)), "M01") == 0);
    CHECK(strcmp(code(0, dial_ring_step(0, find(0, "M15"), -1)), "M17") == 0);
    // 一圈走完每个表盘恰好一次
    for (int m = 0; m < 3; m++) {
        int n = 0, d = dial_main_at(m, 0), start = d;
        do {
            d = dial_ring_step(m, d, 1);
            n++;
        } while (d != start && n < 200);
        int total = 0;
        while (dial_code_get(m, total)) total++;
        CHECK_EQ(n, total - (m == 2));   // 汽车少一个 C58
    }
    CHECK_EQ(dial_ring_step(1, 99, 1), -1);
}

// C58 并进 C59 作配色：注册位置还在（编号查得到），但选择页的顺序、分类、左右滑的圈里都没有它
static void test_hidden(void)
{
    int c58 = find(2, "C58"), c59 = find(2, "C59");
    CHECK(c58 >= 0);
    CHECK(c59 >= 0);
    CHECK_EQ(dial_main_pos(2, c58), -1);
    CHECK_EQ(dial_ring_step(2, c58, 1), -1);
    for (int p = 0; p < dial_main_count(2); p++) CHECK(dial_main_at(2, p) != c58);
    int n = 0;
    for (int g = 0; g < dial_group_count(2); g++)
        for (int i = 0; i < dial_group_size(2, g); i++) {
            CHECK(dial_group_at(2, g, i) != c58);
            n++;
        }
    CHECK_EQ(n, dial_main_count(2));
    // 圈里 C57 → C59
    CHECK(strcmp(code(2, dial_ring_step(2, find(2, "C57"), 1)), "C59") == 0);
    CHECK(strcmp(code(2, dial_ring_step(2, c59, -1)), "C57") == 0);
}

int main(void)
{
    RUN(test_main_order);
    RUN(test_ring);
    RUN(test_hidden);
    return DONE();
}
