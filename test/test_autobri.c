// 主机上跑：cc -I main test/test_autobri.c -o /tmp/t && /tmp/t
// G2 自动亮度：日夜判断（手机 / 设置优先，钟点兜底）和该用哪一档
#include "check.h"
#include "autobri.h"

static void test_night(void)
{
    CHECK(autobri_night(1, false, 12) == 1);   // 手机 / 设置说夜间就是夜间
    CHECK(autobri_night(0, true, 23) == 0);    // 说白天就是白天，不看钟
    CHECK(autobri_night(-1, false, 23) == 0);  // 不知道、钟也没对：白天（宁可亮）
    CHECK(autobri_night(-1, true, 19) == 1 && autobri_night(-1, true, 5) == 1);
    CHECK(autobri_night(-1, true, 6) == 0 && autobri_night(-1, true, 18) == 0);
}

static void test_pick(void)
{
    CHECK(autobri_pick(80, 30, 0, false, 0) == 80);   // 白天：手动亮度
    CHECK(autobri_pick(80, 30, 1, false, 0) == 30);   // 夜间：夜间档
    CHECK(autobri_pick(20, 30, 1, false, 0) == 20);   // 夜间档比白天亮：不调亮
    CHECK(autobri_pick(80, 0, 1, false, 0) == 80);    // brn = 0：关自动亮度
    CHECK(autobri_pick(80, 30, 1, true, 255) == 100); // 手机 #b 优先
    CHECK(autobri_pick(80, 30, 0, true, 70) == 27);   // 70/255 ≈ 27%
    CHECK(autobri_pick(80, 30, 1, false, 70) == 30);  // 手机断了：#b 不算
    CHECK(autobri_pick(80, 30, 0, true, 5) == 5);     // 下限 5%
}

int main(void)
{
    RUN(test_night);
    RUN(test_pick);
    return DONE();
}
