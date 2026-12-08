// OTA 后新固件的自检判定（components/devlink/dl_valid.h）
// cc -I components/devlink test/test_dl_valid.c components/devlink/dl_valid.c -o /tmp/test_dl_valid && /tmp/test_dl_valid
#include <string.h>
#include "check.h"
#include "dl_valid.h"

// 每秒走一步，直到出动作或到 until；返回动作，*at 是出动作的时刻
static dl_valid_act_t run(dl_valid_t *v, int64_t from, int64_t until, bool phone, bool ui, int64_t *at)
{
    for (int64_t t = from; t <= until; t += 1000) {
        dl_valid_act_t a = dl_valid_step(v, t, phone, ui);
        if (a != DL_VALID_NONE) {
            if (at) *at = t;
            return a;
        }
    }
    return DL_VALID_NONE;
}

static void test_not_pending(void)
{
    dl_valid_t v;
    dl_valid_init(&v, false, false);
    CHECK_EQ(run(&v, 0, 600000, false, false, NULL), DL_VALID_NONE);
}

static void test_pass(void)
{
    dl_valid_t v;
    dl_valid_init(&v, true, false);
    int64_t at = 0;
    CHECK_EQ(run(&v, 5000, 100000, false, true, &at), DL_VALID_MARK);
    CHECK_EQ(at, 5000 + DL_VALID_STABLE_MS);
    dl_valid_marked(&v, true);
    CHECK(!v.pending);
    CHECK_EQ(run(&v, at + 1000, 600000, false, true, NULL), DL_VALID_NONE);
}

// 手机要连回来：没连上时稳定也不通过，连上就通过
static void test_need_phone(void)
{
    dl_valid_t v;
    dl_valid_init(&v, true, true);
    CHECK_EQ(run(&v, 0, 60000, false, true, NULL), DL_VALID_NONE);
    CHECK_EQ(dl_valid_step(&v, 61000, true, true), DL_VALID_MARK);
}

static void test_no_phone_90s(void)
{
    dl_valid_t v;
    dl_valid_init(&v, true, true);
    int64_t at = 0;
    CHECK_EQ(run(&v, 0, 200000, false, true, &at), DL_VALID_ROLLBACK);
    CHECK_EQ(at, DL_VALID_PHONE_MS);
    CHECK(strcmp(v.why, "no_phone_90s") == 0);
}

// F5(a)：手机连上了，但界面一直不稳（时好时坏），也没复位：总超时后主动回滚，不能一直挂在待验证
static void test_ui_flapping_timeout(void)
{
    dl_valid_t v;
    dl_valid_init(&v, true, true);
    int64_t at = 0;
    dl_valid_act_t a = DL_VALID_NONE;
    for (int64_t t = 0; t <= 600000 && a == DL_VALID_NONE; t += 1000) {
        a = dl_valid_step(&v, t, true, (t / 1000) % 20 != 0);   // 每 20 秒卡一下，永远凑不满 30 秒
        at = t;
    }
    CHECK_EQ(a, DL_VALID_ROLLBACK);
    CHECK_EQ(at, DL_VALID_TOTAL_MS);
    CHECK(strcmp(v.why, "selftest_timeout") == 0);
}

static void test_ui_never_up_timeout(void)
{
    dl_valid_t v;
    dl_valid_init(&v, true, false);
    int64_t at = 0;
    CHECK_EQ(run(&v, 0, 600000, true, false, &at), DL_VALID_ROLLBACK);
    CHECK_EQ(at, DL_VALID_TOTAL_MS);
}

// F5(b)：写确认失败不算通过，下一步重试；连着失败 DL_VALID_MARK_TRIES 次就回滚
static void test_mark_fails(void)
{
    dl_valid_t v;
    dl_valid_init(&v, true, false);
    int64_t at = 0;
    CHECK_EQ(run(&v, 0, 100000, false, true, &at), DL_VALID_MARK);
    dl_valid_marked(&v, false);
    CHECK(v.pending);
    CHECK_EQ(dl_valid_step(&v, at + 1000, false, true), DL_VALID_MARK);   // 重试一次，成功
    dl_valid_marked(&v, true);
    CHECK(!v.pending);

    dl_valid_init(&v, true, false);
    CHECK_EQ(run(&v, 0, 100000, false, true, &at), DL_VALID_MARK);
    for (int i = 1; i < DL_VALID_MARK_TRIES; i++) {
        dl_valid_marked(&v, false);
        CHECK_EQ(dl_valid_step(&v, at + i * 1000, false, true), DL_VALID_MARK);
    }
    dl_valid_marked(&v, false);
    CHECK_EQ(dl_valid_step(&v, at + 10000, false, true), DL_VALID_ROLLBACK);
    CHECK(strcmp(v.why, "mark_failed") == 0);
}

// F5(c)：回滚 API 失败返回后继续：再试，试满就直接重启（待验证的镜像重启后 bootloader 会退回旧版本）
static void test_rollback_fails(void)
{
    dl_valid_t v;
    dl_valid_init(&v, true, true);
    int64_t at = 0;
    CHECK_EQ(run(&v, 0, 200000, false, true, &at), DL_VALID_ROLLBACK);
    for (int i = 1; i < DL_VALID_RB_TRIES; i++) {
        dl_valid_rollback_failed(&v);
        CHECK_EQ(dl_valid_step(&v, at + i * 1000, true, true), DL_VALID_ROLLBACK);   // 手机这时连上了也不回头
        CHECK(strcmp(v.why, "no_phone_90s") == 0);
    }
    dl_valid_rollback_failed(&v);
    CHECK_EQ(dl_valid_step(&v, at + 10000, true, true), DL_VALID_RESTART);
    CHECK_EQ(dl_valid_step(&v, at + 11000, true, true), DL_VALID_RESTART);   // 重启也没成，接着要
}

int main(void)
{
    RUN(test_not_pending);
    RUN(test_pass);
    RUN(test_need_phone);
    RUN(test_no_phone_90s);
    RUN(test_ui_flapping_timeout);
    RUN(test_ui_never_up_timeout);
    RUN(test_mark_fails);
    RUN(test_rollback_fails);
    return DONE();
}
