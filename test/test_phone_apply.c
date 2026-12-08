// 主机上跑：cc -I main test/test_phone_apply.c main/phone_apply.c main/motonav.c -lm -o /tmp/t && /tmp/t
// S1：导航状态在数据层（ride_state）常驻，只有手机发 C、蓝牙断开（phone_nav_reset）才清。
// 换表盘、换模式、地图订阅（#SM #SD #SP、G,MS）都不经过这里，不会动导航；这里把「导航中收到别的消息」逐条过一遍
#include "check.h"
#include "phone_apply.h"
#include <string.h>

static ride_state_t s;

static void feed(const char *t, int64_t now)
{
    static mn_msg_t m;
    motonav_parse_text((const uint8_t *)t, strlen(t), &m);
    phone_apply(&s, &m, now);
}

static void test_nav_survives(void)
{
    memset(&s, 0, sizeof s);
    feed("L,350", 1000);
    CHECK(s.nav_active && s.nav_dir == 'L' && s.nav_dist_m == 350);
    // 导航中各种别的消息：心跳、位置、天气、音乐、日夜……导航都还在
    const char *other[] = {"P", "#p,1234,100,200,90,30", "#v,30", "#n,1", "#e,5000,1230,3", "#k,60,300"};
    for (size_t i = 0; i < sizeof other / sizeof other[0]; i++) {
        feed(other[i], 2000 + (int64_t)i);
        CHECK(s.nav_active && s.nav_dir == 'L');
    }
    // 手机发 C：清
    feed("C", 3000);
    CHECK(!s.nav_active);
    // 重连后的快照（NavBridge.resend 的方向距离）：导航回来
    feed("R,120", 4000);
    CHECK(s.nav_active && s.nav_dir == 'R' && s.nav_dist_m == 120);
    // 断开（ble.c phone_conn_fn）
    phone_nav_reset(&s);
    CHECK(!s.nav_active);
}

// G 系列：#z 巡航、#J 途经点、#w #Q #b 开关
static void test_gseries(void)
{
    memset(&s, 0, sizeof s);
    s.light_dist_m = -1;
    // 巡航：不进导航态，只记巡航；电子眼、限速照收
    feed("#z,1", 1000);
    CHECK(s.cruise && !s.nav_active);
    feed("#k,60,300", 1100);
    feed("#c,5,10,20,60,2", 1200);
    CHECK(s.cam_limit == 60 && s.cams.n == 1);
    // 不在导航时的 #J 不放特效
    feed("#J", 1300);
    CHECK(s.wp_ms == 0);
    // 关巡航：没在导航，电子眼、限速一起清
    feed("#z,0", 1400);
    CHECK(!s.cruise && s.cam_limit == 0 && s.cams.n == 0);
    // 巡航中开始算路导航：巡航结束
    feed("#z,1", 1500);
    feed("R,300", 1600);
    CHECK(!s.cruise && s.nav_active);
    // 导航中 #z,1 不进巡航；#J 记时间
    feed("#z,1", 1700);
    CHECK(!s.cruise);
    feed("#J", 1800);
    CHECK(s.wp_ms == 1800);
    // 到达：更快路线提示收起
    feed("#h,4", 1850);
    CHECK(s.faster_ms == 1850);
    feed("A,0", 1900);
    CHECK(s.arrive_ms == 1900 && s.faster_ms == 0);
    feed("R,300", 1950);
    // C 清巡航、途经点
    feed("C", 1900);
    CHECK(!s.nav_active && s.wp_ms == 0);
    feed("#z,1", 2000);
    phone_nav_reset(&s);
    CHECK(!s.cruise);
    // 开关：断开不清（phone_nav_reset 不动）
    feed("#w,1", 2100);
    feed("#Q,1", 2200);
    feed("#b,70", 2300);
    phone_nav_reset(&s);
    CHECK(s.map_clean && s.map_curve && s.phone_bri == 70);
    feed("#w,0", 2400);
    CHECK(!s.map_clean);
}

int main(void)
{
    RUN(test_nav_survives);
    RUN(test_gseries);
    return DONE();
}
