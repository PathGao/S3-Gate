// 主机上跑：cc -I main test/test_gesture.c -o /tmp/t && /tmp/t
#include "check.h"
#include "gesture.h"

static void tap(void)
{
    CHECK(gest_is_tap(120, 0, 0));
    CHECK(gest_is_tap(30, 35, -35));
    CHECK(gest_is_tap(600, 0, 0));
    CHECK(!gest_is_tap(29, 0, 0));      // 水珠、颠簸的极短接触
    CHECK(!gest_is_tap(601, 0, 0));     // 按着不放不算点
    CHECK(!gest_is_tap(120, 36, 0));    // 挪了 36 px 算滑
    CHECK(!gest_is_tap(120, 0, -36));
}

static void hold(void)
{
    CHECK_EQ(gest_long(0), -1);
    CHECK_EQ(gest_long(299), -1);       // 正常点按看不到进度环
    CHECK_EQ(gest_long(300), 0);
    CHECK_EQ(gest_long(550), 500);
    CHECK_EQ(gest_long(799), 998);
    CHECK_EQ(gest_long(800), 1000);
    CHECK_EQ(gest_long(5000), 1000);
    // 来电按住接听 0.2 秒在环出现（0.3 秒）之前就完成，两者不抢
    CHECK(200 < GEST_RING_MS);
    CHECK(gest_still(59, -59));
    CHECK(!gest_still(60, 0));
    // 点按上限 0.6 秒 < 长按 0.8 秒：同一次按压不会既是点又是长按
    CHECK(GEST_TAP_MAX_MS < GEST_LONG_MS);
}

static void swipe(void)
{
    CHECK(!gest_swipe_start(23, 0));
    CHECK(gest_swipe_start(-24, 5));
    CHECK(!gest_swipe_start(30, 20));          // 斜着划，竖向太多
    CHECK(GEST_SWIPE_START_PX < 50);           // 比 LVGL 默认认滑动的 50 px 早
    CHECK(GEST_SWIPE_START_PX < GEST_TAP_PX);  // 一开始跟手就不再算点按
    CHECK(gest_swipe_commit(40, 0.5f, 466));   // 快甩：拖得短也换
    CHECK(!gest_swipe_commit(100, 0.1f, 466)); // 慢拖不到三分之一：弹回
    CHECK(gest_swipe_commit(160, 0.0f, 466));  // 拖过三分之一停住松手：换
    CHECK(!gest_swipe_commit(300, -0.5f, 466)); // 拖过了又往回甩：弹回
    CHECK(gest_swipe_ms(300, 1.5f) == 200);    // 跟手速走
    CHECK(gest_swipe_ms(300, 0.1f) == 300);    // 太慢按 0.8 px/ms，封顶 300
    CHECK(gest_swipe_ms(10, 2.0f) == 60);      // 最短 60
}

int main(void)
{
    RUN(tap);
    RUN(hold);
    RUN(swipe);
    return DONE();
}
