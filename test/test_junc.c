// 主机上跑：cc -I main -I main/dials test/test_junc.c main/dials/junc.c -o /tmp/test_junc && /tmp/test_junc
#include "check.h"
#include "junc.h"

// 一段里：起点 0，一半 500，到路口 1000；换路口（转向变了）从头算
static void reset_on_new_turn(void)
{
    junc_t j = {0};
    CHECK_EQ(junc_permille(&j, true, 'R', 400), 0);
    CHECK_EQ(junc_permille(&j, true, 'R', 200), 500);
    CHECK_EQ(junc_permille(&j, true, 'R', 0), 1000);
    CHECK_EQ(junc_permille(&j, true, 'L', 300), 0);     // 下一个是左转：重置，起始 300
    CHECK_EQ(junc_permille(&j, true, 'L', 150), 500);
    CHECK_EQ(junc_permille(&j, true, 'L', 30), 900);
}

// 起始距离超过 1 km 按 1 km 算：1 km 外圆点不动，进 1 km 后才走
static void cap(void)
{
    junc_t j = {0};
    CHECK_EQ(junc_permille(&j, true, 'S', 5000), 0);
    CHECK_EQ(junc_permille(&j, true, 'S', 3000), 0);
    CHECK_EQ(junc_permille(&j, true, 'S', 1000), 0);
    CHECK_EQ(junc_permille(&j, true, 'S', 750), 250);
    CHECK_EQ(junc_permille(&j, true, 'S', 100), 900);
}

// 距离突然变大：同向的下一个路口、重新规划路线，都算新的一段；几米的抖动不算
static void jump(void)
{
    junc_t j = {0};
    CHECK_EQ(junc_permille(&j, true, 'R', 600), 0);
    CHECK_EQ(junc_permille(&j, true, 'R', 20), 966);
    CHECK_EQ(junc_permille(&j, true, 'R', 400), 0);     // 同是右转，距离从 20 跳到 400：新的一段
    CHECK_EQ(junc_permille(&j, true, 'R', 200), 500);
    CHECK_EQ(junc_permille(&j, true, 'R', 210), 475);   // 抖了 10 m：还是这一段
    CHECK_EQ(junc_permille(&j, true, 'R', 1800), 0);    // 重新规划，远了：起始按上限 1000
    CHECK_EQ(junc_permille(&j, true, 'R', 500), 500);
}

// 不在导航、距离无效：-1，再开始导航从头算
static void off(void)
{
    junc_t j = {0};
    CHECK_EQ(junc_permille(&j, false, 'R', 300), -1);
    CHECK_EQ(junc_permille(&j, true, 'R', 300), 0);
    CHECK_EQ(junc_permille(&j, true, 'R', 100), 666);
    CHECK_EQ(junc_permille(&j, false, 'R', 100), -1);
    CHECK_EQ(junc_permille(&j, true, 'R', 100), 0);     // 导航断过：这一段从 100 重新起
    CHECK_EQ(junc_permille(&j, true, 'R', -1), -1);
    CHECK_EQ(junc_permille(&j, true, 'A', 0), 1000);    // 刚换上就在路口
}

int main(void)
{
    RUN(reset_on_new_turn);
    RUN(cap);
    RUN(jump);
    RUN(off);
    return DONE();
}
