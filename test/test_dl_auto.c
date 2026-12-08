// cc -I components/devlink test/test_dl_auto.c components/devlink/dl_auto.c -o /tmp/test_dl_auto && /tmp/test_dl_auto
#include <string.h>
#include "check.h"
#include "dl_auto.h"

static void test_moving(void)
{
    CHECK(dl_moving(true, 3.5f, 1000, 2000));
    CHECK(!dl_moving(true, 3.0f, 1000, 2000));    // 恰好 3 不算
    CHECK(!dl_moving(false, 50, 1000, 2000));     // 没有车速来源
    CHECK(!dl_moving(true, 50, 1000, 1000 + DL_SPEED_STALE_MS));   // 车速过期算停着
}

static void test_busy(void)
{
    dl_quiet_in_t q = {.phone = true, .nav_active = true, .nav_dir = 'L', .nav_dist_m = 499, .now = 100000};
    CHECK(dl_busy(&q) && strcmp(dl_busy(&q), "turn") == 0);
    q.nav_dist_m = 500;
    CHECK(dl_busy(&q) == NULL);
    q.nav_dist_m = 100;
    q.nav_dir = 'A';               // 到达不算路口
    CHECK(dl_busy(&q) == NULL);
    q.nav_dir = 'R';
    q.phone = false;               // 手机断了，导航作废
    CHECK(dl_busy(&q) == NULL);
    q.popup = true;
    CHECK(dl_busy(&q) && strcmp(dl_busy(&q), "popup") == 0);
    q.popup = false;
    q.touch_ms = 100000 - DL_TOUCH_QUIET_MS + 1;
    CHECK(dl_busy(&q) && strcmp(dl_busy(&q), "touch") == 0);
    q.touch_ms = 100000 - DL_TOUCH_QUIET_MS;
    CHECK(dl_busy(&q) == NULL);
}

// 按键：抖动不出事件；短按松开时出 SHORT；按住 0.6 秒出 HOLD_START，松开出 HOLD_END；30 秒自动结束
static void test_key(void)
{
    dl_key_t k;
    dl_key_init(&k);
    int64_t t = 0;
    int ev[8] = {0};
    // 抖动：10 ms 一变，持续 100 ms
    for (int i = 0; i < 10; i++, t += 10) ev[dl_key_step(&k, i & 1, t)]++;
    dl_key_step(&k, false, t);
    for (int i = 0; i < 10; i++, t += 10) ev[dl_key_step(&k, false, t)]++;
    CHECK_EQ(ev[DL_KEY_SHORT] + ev[DL_KEY_HOLD_START] + ev[DL_KEY_HOLD_END], 0);
    // 短按 200 ms
    memset(ev, 0, sizeof ev);
    for (int i = 0; i < 10; i++, t += 20) ev[dl_key_step(&k, true, t)]++;
    for (int i = 0; i < 5; i++, t += 20) ev[dl_key_step(&k, false, t)]++;
    CHECK_EQ(ev[DL_KEY_SHORT], 1);
    CHECK_EQ(ev[DL_KEY_HOLD_START], 0);
    // 按住 2 秒
    memset(ev, 0, sizeof ev);
    int64_t start = -1;
    for (int i = 0; i < 100; i++, t += 20) {
        dl_key_ev_t e = dl_key_step(&k, true, t);
        if (e == DL_KEY_HOLD_START) start = t;
        ev[e]++;
    }
    CHECK_EQ(ev[DL_KEY_HOLD_START], 1);
    CHECK(start >= 0 && start - (t - 2000) >= DL_KEY_HOLD_MS);
    for (int i = 0; i < 5; i++, t += 20) ev[dl_key_step(&k, false, t)]++;
    CHECK_EQ(ev[DL_KEY_HOLD_END], 1);
    CHECK_EQ(ev[DL_KEY_SHORT], 0);
    // 按住 40 秒：30 秒到点结束一次，松手不再出
    memset(ev, 0, sizeof ev);
    for (int i = 0; i < 2000; i++, t += 20) ev[dl_key_step(&k, true, t)]++;
    for (int i = 0; i < 5; i++, t += 20) ev[dl_key_step(&k, false, t)]++;
    CHECK_EQ(ev[DL_KEY_HOLD_START], 1);
    CHECK_EQ(ev[DL_KEY_HOLD_END], 1);
    CHECK_EQ(ev[DL_KEY_SHORT], 0);
}

static void test_errwin(void)
{
    dl_errwin_t w;
    dl_errwin_init(&w, 10);
    uint32_t s = 0;
    for (int i = 0; i < 10; i++) s = dl_errwin_push(&w, 3);
    CHECK_EQ(s, 30);
    s = dl_errwin_push(&w, 0);   // 最老那秒出窗
    CHECK_EQ(s, 27);
    for (int i = 0; i < 9; i++) s = dl_errwin_push(&w, 0);
    CHECK_EQ(s, 0);
}

static const dl_auto_cfg_t CFG = {.err_n = 20, .heap_min = 16384, .cooldown_ms = 60000};

static void test_auto_errors_heap(void)
{
    dl_auto_t a;
    dl_auto_init(&a);
    dl_auto_in_t in = {.now = 1000, .err_win = 20, .heap_min = 50000};
    CHECK(dl_auto_step(&a, &CFG, &in) == NULL);   // 恰好阈值不报
    in.now = 2000;
    in.err_win = 21;
    const char *w = dl_auto_step(&a, &CFG, &in);
    CHECK(w && strcmp(w, "log_errors") == 0);
    in.now = 3000;
    CHECK(dl_auto_step(&a, &CFG, &in) == NULL);   // 冷却中
    in.now = 2000 + 60000;
    CHECK(dl_auto_step(&a, &CFG, &in) != NULL);
    in.err_win = 0;
    in.heap_min = 16383;
    in.now += 1000;
    w = dl_auto_step(&a, &CFG, &in);
    CHECK(w && strcmp(w, "heap_low") == 0);
    in.now += 100000;
    CHECK(dl_auto_step(&a, &CFG, &in) == NULL);   // 一次开机只报一次
}

// 骑行中手机断开：断开那一拍车速已经作废，靠上一拍的「在动」判断；停着断开不报
static void test_auto_phone_drop(void)
{
    dl_auto_t a;
    dl_auto_init(&a);
    dl_auto_in_t in = {.now = 0, .heap_min = 1 << 20, .phone = true, .moving = true};
    CHECK(dl_auto_step(&a, &CFG, &in) == NULL);
    in.now = 1000;
    in.phone = false;
    in.moving = false;
    const char *w = dl_auto_step(&a, &CFG, &in);
    CHECK(w && strcmp(w, "phone_drop_moving") == 0);
    in.now = 2000;
    in.phone = true;
    dl_auto_step(&a, &CFG, &in);   // 停着重连
    in.now = 3000;
    in.phone = false;
    CHECK(dl_auto_step(&a, &CFG, &in) == NULL);   // 停着断开
    // 开机第一拍没有「上一拍」：不报
    dl_auto_init(&a);
    in.phone = false;
    CHECK(dl_auto_step(&a, &CFG, &in) == NULL);
}

// 导航中「数据中断」而且最近 10 秒内在动：一段中断只报一次，恢复后再中断（过了冷却）再报
static void test_auto_nav_stale(void)
{
    dl_auto_t a;
    dl_auto_init(&a);
    dl_auto_in_t in = {.now = 1000, .heap_min = 1 << 20, .phone = true, .moving = true};
    CHECK(dl_auto_step(&a, &CFG, &in) == NULL);
    in.now = 6000;
    in.moving = false;   // 手机车速跟着过期
    in.nav_stale = true;
    const char *w = dl_auto_step(&a, &CFG, &in);
    CHECK(w && strcmp(w, "nav_stale_moving") == 0);
    in.now = 7000;
    CHECK(dl_auto_step(&a, &CFG, &in) == NULL);   // 同一段中断不重复报
    in.now = 8000;
    in.nav_stale = false;
    in.moving = true;
    CHECK(dl_auto_step(&a, &CFG, &in) == NULL);   // 恢复
    in.now = 9000;
    in.nav_stale = true;
    CHECK(dl_auto_step(&a, &CFG, &in) == NULL);   // 冷却中（离上次 3 秒）
    in.now = 6000 + 60000;
    in.moving = true;
    w = dl_auto_step(&a, &CFG, &in);
    CHECK(w && strcmp(w, "nav_stale_moving") == 0);   // 一直中断，冷却过了补报一次
    in.now += 1000;
    CHECK(dl_auto_step(&a, &CFG, &in) == NULL);
    // 停着的「数据中断」不报：最近一次在动是 10 秒以前
    dl_auto_init(&a);
    in = (dl_auto_in_t){.now = 1000, .heap_min = 1 << 20, .phone = true, .moving = true};
    dl_auto_step(&a, &CFG, &in);
    in.moving = false;
    in.now = 1000 + DL_STALE_MOVING_MS;
    in.nav_stale = true;
    CHECK(dl_auto_step(&a, &CFG, &in) != NULL);   // 恰好 10 秒还算
    dl_auto_init(&a);
    in = (dl_auto_in_t){.now = 1000, .heap_min = 1 << 20, .phone = true, .moving = true};
    dl_auto_step(&a, &CFG, &in);
    in.moving = false;
    in.now = 1001 + DL_STALE_MOVING_MS;
    in.nav_stale = true;
    CHECK(dl_auto_step(&a, &CFG, &in) == NULL);
    // 开机后从没动过也不报
    dl_auto_init(&a);
    in = (dl_auto_in_t){.now = 1000, .heap_min = 1 << 20, .phone = true, .nav_stale = true};
    CHECK(dl_auto_step(&a, &CFG, &in) == NULL);
}

static void test_auto_boot(void)
{
    CHECK(dl_auto_boot("panic") != NULL);
    CHECK(dl_auto_boot("task_wdt") != NULL);
    CHECK(dl_auto_boot("int_wdt") != NULL);
    CHECK(dl_auto_boot("wdt") != NULL);
    CHECK(dl_auto_boot("poweron") == NULL);
    CHECK(dl_auto_boot("sw") == NULL);
}

int main(void)
{
    RUN(test_moving);
    RUN(test_busy);
    RUN(test_key);
    RUN(test_errwin);
    RUN(test_auto_errors_heap);
    RUN(test_auto_phone_drop);
    RUN(test_auto_nav_stale);
    RUN(test_auto_boot);
    return DONE();
}
