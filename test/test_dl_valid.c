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

// ---------- 端到端（dl_valid_require）----------

// 走到第一次 E2E_REQ（手机连着就马上要），返回发请求的时刻
static int64_t until_req(dl_valid_t *v, int64_t from, bool phone)
{
    int64_t at = -1;
    CHECK_EQ(run(v, from, from + 60000, phone, true, &at), DL_VALID_E2E_REQ);
    return at;
}

// USB 刷的（不是待验证）：require 不起作用，什么都不要
static void test_e2e_not_pending(void)
{
    dl_valid_t v;
    dl_valid_init(&v, false, false);
    dl_valid_require(&v, 7, true);
    CHECK(!v.need_e2e && !v.need_wifi);
    CHECK_EQ(run(&v, 0, 600000, true, true, NULL), DL_VALID_NONE);
    CHECK(dl_valid_e2e_ack(&v, 7, 1000) != NULL);
}

// 收到对的确认后转正（非 OTA 开机：不要求 WiFi）
static void test_e2e_ack_then_mark(void)
{
    dl_valid_t v;
    dl_valid_init(&v, true, true);
    dl_valid_require(&v, 0, false);
    // 手机没连上时不发请求（不往事件环里堆），界面稳定了也不转正
    CHECK_EQ(run(&v, 0, 40000, false, true, NULL), DL_VALID_NONE);
    int64_t at = until_req(&v, 41000, true);
    CHECK_EQ(at, 41000);
    CHECK_EQ(v.phone_ms, 41000);
    CHECK_EQ(dl_valid_step(&v, at + 1000, true, true), DL_VALID_NONE);   // 等确认，不转正
    CHECK(dl_valid_e2e_ack(&v, 0, at + 2000) == NULL);
    CHECK_EQ(v.ack_ms, at + 2000);
    CHECK_EQ(dl_valid_step(&v, at + 3000, true, true), DL_VALID_MARK);   // 不要求 WiFi：直接转正
    dl_valid_marked(&v, true);
    CHECK(!v.pending);
    CHECK_EQ(v.wifi_ms, -1);
}

// 确认丢了：手机连着时每 DL_VALID_E2E_REQ_MS 重发一次请求
static void test_e2e_req_repeats(void)
{
    dl_valid_t v;
    dl_valid_init(&v, true, false);
    dl_valid_require(&v, 5, false);
    int64_t at = until_req(&v, 0, true);
    int64_t next = -1;
    CHECK_EQ(run(&v, at + 1000, at + 60000, true, true, &next), DL_VALID_E2E_REQ);
    CHECK_EQ(next - at, DL_VALID_E2E_REQ_MS);
}

// sid 对不上的确认不算；对的来了才算
static void test_e2e_wrong_sid(void)
{
    dl_valid_t v;
    dl_valid_init(&v, true, false);
    dl_valid_require(&v, 7, false);
    int64_t at = until_req(&v, 0, true);
    const char *e = dl_valid_e2e_ack(&v, 6, at + 500);
    CHECK(e && strcmp(e, "sid") == 0);
    CHECK(!v.acked);
    dl_valid_act_t a = run(&v, at + 1000, 600000, true, true, &at);
    while (a == DL_VALID_E2E_REQ) a = run(&v, at + 1000, 600000, true, true, &at);
    CHECK_EQ(a, DL_VALID_ROLLBACK);   // 界面一直稳定、手机一直连着，只差确认
    CHECK_EQ(at, DL_VALID_E2E_MS);
    CHECK(strcmp(v.why, "no_e2e_ack") == 0);
    CHECK(dl_valid_e2e_ack(&v, 7, at + 500) != NULL);   // 已经决定回滚：晚到的对的确认也不回头
}

// 等不到确认就回滚（手机连着、界面稳定，但 Mac 那边没回）
static void test_e2e_no_ack(void)
{
    dl_valid_t v;
    dl_valid_init(&v, true, true);
    dl_valid_require(&v, 3, true);
    int64_t at = 0;
    dl_valid_act_t a;
    int reqs = 0;
    for (a = run(&v, 0, 600000, true, true, &at); a == DL_VALID_E2E_REQ; a = run(&v, at + 1000, 600000, true, true, &at))
        reqs++;
    CHECK_EQ(a, DL_VALID_ROLLBACK);
    CHECK_EQ(at, DL_VALID_E2E_MS);
    CHECK(strcmp(v.why, "no_e2e_ack") == 0);
    CHECK_EQ(reqs, DL_VALID_E2E_MS / DL_VALID_E2E_REQ_MS);
    CHECK_EQ(v.wifi_tries, 0);   // 没收到确认之前不开 WiFi
}

// 需要手机、手机没回来：原因还是 no_phone_90s（比 no_e2e_ack 先到）
static void test_e2e_no_phone(void)
{
    dl_valid_t v;
    dl_valid_init(&v, true, true);
    dl_valid_require(&v, 3, true);
    int64_t at = 0;
    CHECK_EQ(run(&v, 0, 600000, false, true, &at), DL_VALID_ROLLBACK);
    CHECK_EQ(at, DL_VALID_PHONE_MS);
    CHECK(strcmp(v.why, "no_phone_90s") == 0);
}

// 重启前手机没连着：不按 90 秒回滚，但还是要等到确认（手机晚点连上也行）
static void test_e2e_phone_late(void)
{
    dl_valid_t v;
    dl_valid_init(&v, true, false);
    dl_valid_require(&v, 0, false);
    CHECK_EQ(run(&v, 0, 100000, false, true, NULL), DL_VALID_NONE);
    int64_t at = until_req(&v, 101000, true);
    CHECK(dl_valid_e2e_ack(&v, 0, at + 3000) == NULL);
    CHECK_EQ(dl_valid_step(&v, at + 4000, true, true), DL_VALID_MARK);
}

// OTA 后的开机：确认以后试连热点，拿到 IP 才转正
static void test_ota_wifi_ok(void)
{
    dl_valid_t v;
    dl_valid_init(&v, true, true);
    dl_valid_require(&v, 9, true);
    int64_t at = until_req(&v, 0, true);
    CHECK(dl_valid_e2e_ack(&v, 9, at + 4000) == NULL);
    CHECK_EQ(dl_valid_step(&v, at + 5000, true, true), DL_VALID_WIFI);
    CHECK_EQ(v.wifi_tries, 1);
    CHECK_EQ(run(&v, at + 6000, at + 20000, true, true, NULL), DL_VALID_NONE);   // 连着热点：不重复开，也不转正
    dl_valid_wifi_done(&v, true, at + 21000);
    CHECK_EQ(v.wifi_ms, at + 21000);
    int64_t m = 0;
    CHECK_EQ(run(&v, at + 22000, 600000, true, true, &m), DL_VALID_MARK);
    CHECK(m < DL_VALID_TOTAL_MS);
}

// OTA 后的开机 WiFi 一直连不上：试满次数就回滚 no_wifi
static void test_ota_wifi_fail(void)
{
    dl_valid_t v;
    dl_valid_init(&v, true, true);
    dl_valid_require(&v, 9, true);
    int64_t at = until_req(&v, 0, true);
    CHECK(dl_valid_e2e_ack(&v, 9, at + 1000) == NULL);
    int64_t t = at + 2000;
    for (int i = 1; i <= DL_VALID_WIFI_TRIES; i++) {
        CHECK_EQ(dl_valid_step(&v, t, true, true), DL_VALID_WIFI);
        CHECK_EQ(v.wifi_tries, i);
        t += 21000;
        dl_valid_wifi_done(&v, false, t);
        t += 1000;
    }
    CHECK_EQ(dl_valid_step(&v, t, true, true), DL_VALID_ROLLBACK);
    CHECK(strcmp(v.why, "no_wifi") == 0);
    CHECK(t < DL_VALID_TOTAL_MS);
}

// WiFi 检查一直没结果（卡住）：总超时回滚，原因写 no_wifi，不是笼统的 selftest_timeout
static void test_ota_wifi_stuck(void)
{
    dl_valid_t v;
    dl_valid_init(&v, true, false);
    dl_valid_require(&v, 9, true);
    int64_t at = until_req(&v, 0, true);
    CHECK(dl_valid_e2e_ack(&v, 9, at + 1000) == NULL);
    CHECK_EQ(dl_valid_step(&v, at + 2000, true, true), DL_VALID_WIFI);
    CHECK_EQ(run(&v, at + 3000, 600000, true, true, &at), DL_VALID_ROLLBACK);
    CHECK_EQ(at, DL_VALID_TOTAL_MS);
    CHECK(strcmp(v.why, "no_wifi") == 0);
}

// 时间窗口：手机卡在 89 秒才连回来、Mac 回得也慢，确认和两次 WiFi 都用满，仍在总超时之内
static void test_window_budget(void)
{
    CHECK(DL_VALID_PHONE_MS < DL_VALID_E2E_MS);
    CHECK(DL_VALID_E2E_MS + DL_VALID_WIFI_TRIES * 22000 < DL_VALID_TOTAL_MS);
    dl_valid_t v;
    dl_valid_init(&v, true, true);
    dl_valid_require(&v, 4, true);
    CHECK_EQ(run(&v, 0, 88000, false, true, NULL), DL_VALID_NONE);
    int64_t at = until_req(&v, 89000, true);
    CHECK(dl_valid_e2e_ack(&v, 4, DL_VALID_E2E_MS - 1000) == NULL);
    int64_t t = DL_VALID_E2E_MS;
    CHECK_EQ(dl_valid_step(&v, t, true, true), DL_VALID_WIFI);
    dl_valid_wifi_done(&v, false, t + 21000);
    CHECK_EQ(dl_valid_step(&v, t + 22000, true, true), DL_VALID_WIFI);
    dl_valid_wifi_done(&v, true, t + 43000);
    CHECK_EQ(dl_valid_step(&v, t + 44000, true, true), DL_VALID_MARK);
    (void)at;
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
    RUN(test_e2e_not_pending);
    RUN(test_e2e_ack_then_mark);
    RUN(test_e2e_req_repeats);
    RUN(test_e2e_wrong_sid);
    RUN(test_e2e_no_ack);
    RUN(test_e2e_no_phone);
    RUN(test_e2e_phone_late);
    RUN(test_ota_wifi_ok);
    RUN(test_ota_wifi_fail);
    RUN(test_ota_wifi_stuck);
    RUN(test_window_budget);
    return DONE();
}
