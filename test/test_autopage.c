// 主机上跑：cc -I main test/test_autopage.c main/autopage.c -o /tmp/t && /tmp/t
#include "check.h"
#include "autopage.h"

enum { GRID = 0, CLIMB = 5 };

static autopage_climb_t c;
static int cur;

// 一拍：返回动作，照做（改 cur）
static int step(uint8_t st, int64_t now, bool may)
{
    int to = -1;
    int a = autopage_climb_step(&c, st, now, true, cur, CLIMB, true, may, &to);
    if (a != AUTOPAGE_NONE) cur = to;
    return a;
}

static void may(void)
{
    CHECK(autopage_may(false, false, 10000, 0));
    CHECK(!autopage_may(true, false, 10000, 0));        // P1 菜单开着
    CHECK(!autopage_may(false, true, 10000, 0));        // 弹出层
    CHECK(!autopage_may(false, false, 10000, 7001));    // P3 刚碰过
    CHECK(autopage_may(false, false, 10000, 7000));
}

// 原来的行为：坡起点切过去，登顶 10 秒切回
static void normal(void)
{
    autopage_climb_reset(&c);
    cur = GRID;
    CHECK_EQ(step(0, 0, true), AUTOPAGE_NONE);
    CHECK_EQ(step(1, 1000, true), AUTOPAGE_NONE);       // 前方有坡：不切
    CHECK_EQ(step(2, 2000, true), AUTOPAGE_TO_CLIMB);
    CHECK_EQ(cur, CLIMB);
    CHECK_EQ(step(2, 3000, true), AUTOPAGE_NONE);
    CHECK_EQ(step(3, 4000, true), AUTOPAGE_NONE);       // 登顶，留 10 秒
    CHECK_EQ(step(3, 13999, true), AUTOPAGE_NONE);
    CHECK_EQ(step(3, 14000, true), AUTOPAGE_BACK);
    CHECK_EQ(cur, GRID);
    CHECK_EQ(step(3, 15000, true), AUTOPAGE_NONE);
    CHECK_EQ(step(0, 16000, true), AUTOPAGE_NONE);
}

// P1：坡起点时菜单开着，不切；菜单超时回表盘后还在坡上，再切
static void menu_open(void)
{
    autopage_climb_reset(&c);
    cur = GRID;
    step(0, 0, true);
    CHECK_EQ(step(2, 1000, false), AUTOPAGE_NONE);
    CHECK_EQ(step(2, 5000, false), AUTOPAGE_NONE);
    CHECK_EQ(step(2, 11000, true), AUTOPAGE_TO_CLIMB);
    CHECK_EQ(cur, CLIMB);
    // 菜单开到登顶后才关：不再切过去
    autopage_climb_reset(&c);
    cur = GRID;
    step(0, 0, true);
    step(2, 1000, false);
    step(3, 8000, false);
    CHECK_EQ(step(3, 12000, true), AUTOPAGE_NONE);
    CHECK_EQ(cur, GRID);
}

// P3：刚碰过屏，等 3 秒没碰再切；切回同样等
static void touched(void)
{
    autopage_climb_reset(&c);
    cur = GRID;
    step(0, 0, true);
    CHECK_EQ(step(2, 1000, false), AUTOPAGE_NONE);
    CHECK_EQ(step(2, 2000, false), AUTOPAGE_NONE);
    CHECK_EQ(step(2, 4000, true), AUTOPAGE_TO_CLIMB);
    step(0, 5000, false);                               // 爬坡结束那一刻刚碰过屏
    CHECK_EQ(cur, CLIMB);
    CHECK_EQ(step(0, 6000, false), AUTOPAGE_NONE);
    CHECK_EQ(step(0, 8000, true), AUTOPAGE_BACK);
    CHECK_EQ(cur, GRID);
}

// P2：坡上手动操作过（滑走、长按进菜单、菜单里选表盘），这段坡不再切过去也不切回
static void manual(void)
{
    autopage_climb_reset(&c);
    cur = GRID;
    step(0, 0, true);
    step(2, 1000, true);
    CHECK_EQ(cur, CLIMB);
    autopage_climb_manual(&c);                          // 长按进菜单
    cur = 3;                                            // 菜单里选了别的表盘
    CHECK_EQ(step(2, 5000, true), AUTOPAGE_NONE);
    CHECK_EQ(step(0, 9000, true), AUTOPAGE_NONE);
    CHECK_EQ(cur, 3);
    // 没调 manual、只是滑走了：结束时也不切回（人已经不在爬坡页）
    autopage_climb_reset(&c);
    cur = GRID;
    step(0, 0, true);
    step(2, 1000, true);
    cur = 2;
    CHECK_EQ(step(0, 3000, true), AUTOPAGE_NONE);
    CHECK_EQ(cur, 2);
}

// 侧页（P5）
static void side(void)
{
    CHECK(autopage_side_return(2, true, false, 15001, true));
    CHECK(!autopage_side_return(2, true, false, 15001, false));   // 菜单开着、刚碰过
    CHECK(autopage_side_return(2, true, true, 100, true));
    CHECK(!autopage_side_return(2, false, false, 99999, true));   // 没导航
    CHECK(autopage_side_return(1, true, true, 3001, true));
    CHECK(!autopage_side_return(1, true, true, 2999, true));
    CHECK(!autopage_side_return(0, true, true, 99999, true));
}

int main(void)
{
    RUN(may);
    RUN(normal);
    RUN(menu_open);
    RUN(touched);
    RUN(manual);
    RUN(side);
    return DONE();
}
