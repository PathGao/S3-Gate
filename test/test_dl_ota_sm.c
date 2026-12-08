// cc -I components/devlink test/test_dl_ota_sm.c components/devlink/dl_ota_sm.c -o /tmp/test_dl_ota_sm && /tmp/test_dl_ota_sm
#include "check.h"
#include "dl_ota_sm.h"

#define MAX (8u << 20)

static void recv_all(dl_ota_t *o, uint32_t sid, uint32_t size)
{
    for (uint32_t off = 0; off < size; off += 16384) {
        uint32_t n = size - off < 16384 ? size - off : 16384;
        dl_ota_chunk(o, sid, off, n, 0);
    }
}

static void test_happy_path(void)
{
    dl_ota_t o;
    dl_ota_init(&o);
    dl_ota_out_t r = dl_ota_start(&o, 7, 40000, MAX, 0);
    CHECK_EQ(r.act, DL_OTA_BEGIN);
    r = dl_ota_chunk(&o, 7, 0, 16384, 1);
    CHECK_EQ(r.act, DL_OTA_WRITE);
    CHECK_EQ(r.off, 16384);
    CHECK(!r.done);
    dl_ota_chunk(&o, 7, 16384, 16384, 2);
    r = dl_ota_chunk(&o, 7, 32768, 7232, 3);
    CHECK(r.done);
    r = dl_ota_verified(&o, true, 4);
    CHECK_EQ(r.act, DL_OTA_SHOW);
    CHECK_EQ(o.st, DL_OTA_READY);
    r = dl_ota_tick(&o, 5, false);   // 不忙：tick 直接切换
    CHECK_EQ(r.act, DL_OTA_APPLY);
    CHECK_EQ(o.st, DL_OTA_IDLE);
}

// 守卫：忙时（快到路口、弹出层、刚碰过屏）不切换、状态不变；不忙时切换。没收齐不能切换、不能宣布校验通过
static void test_guards(void)
{
    dl_ota_t o;
    dl_ota_init(&o);
    CHECK_EQ(dl_ota_apply(&o, false).act, DL_OTA_REJECT);
    dl_ota_start(&o, 1, 100, MAX, 0);
    CHECK_EQ(dl_ota_apply(&o, false).act, DL_OTA_REJECT);
    CHECK_EQ(dl_ota_tick(&o, 1, false).act, DL_OTA_NONE);
    CHECK_EQ(dl_ota_verified(&o, true, 0).act, DL_OTA_REJECT);
    CHECK_EQ(o.st, DL_OTA_RECV);
    dl_ota_chunk(&o, 1, 0, 100, 0);
    dl_ota_verified(&o, true, 0);
    dl_ota_out_t r = dl_ota_apply(&o, true);
    CHECK_EQ(r.act, DL_OTA_REJECT);
    CHECK_EQ(o.st, DL_OTA_READY);
    // 一直忙就一直等：不过期（一天以后仍在待切换）
    for (int64_t t = 0; t <= 24LL * 3600 * 1000; t += 60000) CHECK_EQ(dl_ota_tick(&o, t, true).act, DL_OTA_NONE);
    CHECK_EQ(o.st, DL_OTA_READY);
    CHECK_EQ(dl_ota_start(&o, 2, MAX + 1, MAX, 0).act, DL_OTA_REJECT);   // 比分区大
    CHECK_EQ(o.st, DL_OTA_READY);
    r = dl_ota_apply(&o, false);
    CHECK_EQ(r.act, DL_OTA_APPLY);
    CHECK_EQ(o.st, DL_OTA_IDLE);
}

// 迟到的旧会话块丢掉；偏移不对的块丢掉；超长块不越界
static void test_stale_and_out_of_order(void)
{
    dl_ota_t o;
    dl_ota_init(&o);
    dl_ota_start(&o, 1, 50000, MAX, 0);
    dl_ota_chunk(&o, 1, 0, 16384, 0);
    dl_ota_start(&o, 2, 30000, MAX, 0);   // 新会话作废旧的
    CHECK_EQ(o.off, 0);
    dl_ota_out_t r = dl_ota_chunk(&o, 1, 16384, 16384, 0);
    CHECK_EQ(r.act, DL_OTA_NONE);
    CHECK_EQ(o.off, 0);
    CHECK_EQ(dl_ota_fail(&o, 1, "x", 0).act, DL_OTA_NONE);   // 旧会话的失败不算数
    CHECK_EQ(o.tries, 0);
    r = dl_ota_chunk(&o, 2, 16384, 16384, 0);   // 跳过了第一块
    CHECK_EQ(r.act, DL_OTA_REQ);
    CHECK_EQ(r.off, 0);
    r = dl_ota_chunk(&o, 2, 0, 40000, 0);       // 超过剩余大小
    CHECK_EQ(r.act, DL_OTA_REQ);
    CHECK_EQ(o.off, 0);
    recv_all(&o, 2, 30000);
    CHECK_EQ(o.off, 30000);
}

// 失败自动重试：退避 20、40、60 秒，从头再下；第 4 次失败放弃。校验错、卡住都算失败
static void test_retry(void)
{
    dl_ota_t o;
    dl_ota_init(&o);
    dl_ota_start(&o, 1, 10, MAX, 0);
    dl_ota_out_t r = dl_ota_fail(&o, 1, "wifi", 1000);
    CHECK_EQ(r.act, DL_OTA_RETRY);
    CHECK_EQ(r.tries, 1);
    CHECK_EQ(o.st, DL_OTA_WAIT);
    CHECK_EQ(dl_ota_tick(&o, 1000 + DL_OTA_BACKOFF_MS - 1, false).act, DL_OTA_NONE);
    CHECK_EQ(dl_ota_chunk(&o, 1, 0, 10, 0).act, DL_OTA_NONE);   // 退避中不收
    r = dl_ota_tick(&o, 1000 + DL_OTA_BACKOFF_MS, false);
    CHECK_EQ(r.act, DL_OTA_BEGIN);
    CHECK_EQ(o.st, DL_OTA_RECV);
    CHECK_EQ(o.off, 0);

    dl_ota_chunk(&o, 1, 0, 10, 30000);
    r = dl_ota_verified(&o, false, 30000);   // 校验错
    CHECK_EQ(r.act, DL_OTA_RETRY);
    CHECK_EQ(r.tries, 2);
    CHECK_EQ(o.retry_ms, 30000 + 2 * DL_OTA_BACKOFF_MS);
    CHECK_EQ(dl_ota_tick(&o, o.retry_ms, false).act, DL_OTA_BEGIN);

    int64_t t = o.last_ms;
    CHECK_EQ(dl_ota_tick(&o, t + DL_OTA_STALL_MS - 1, false).act, DL_OTA_NONE);
    r = dl_ota_tick(&o, t + DL_OTA_STALL_MS, false);   // 卡住
    CHECK_EQ(r.act, DL_OTA_RETRY);
    CHECK_EQ(r.tries, 3);
    dl_ota_tick(&o, o.retry_ms, false);
    r = dl_ota_fail(&o, 1, "http", o.last_ms);   // 第 4 次失败：放弃
    CHECK_EQ(r.act, DL_OTA_ABORT);
    CHECK_EQ(r.tries, DL_OTA_TRIES);
    CHECK_EQ(o.st, DL_OTA_IDLE);
}

static void test_cancel(void)
{
    dl_ota_t o;
    dl_ota_init(&o);
    CHECK_EQ(dl_ota_cancel(&o, "x").act, DL_OTA_NONE);
    dl_ota_start(&o, 1, 10, MAX, 0);
    CHECK_EQ(dl_ota_cancel(&o, "x").act, DL_OTA_ABORT);
    CHECK_EQ(dl_ota_chunk(&o, 1, 0, 10, 0).act, DL_OTA_NONE);   // 取消以后迟到的块不再写
    dl_ota_start(&o, 2, 10, MAX, 0);
    dl_ota_fail(&o, 2, "wifi", 0);
    CHECK_EQ(dl_ota_cancel(&o, "x").act, DL_OTA_ABORT);          // 退避中也能取消
    CHECK_EQ(dl_ota_tick(&o, 1000000, false).act, DL_OTA_NONE);  // 取消以后不再重试
}

int main(void)
{
    RUN(test_happy_path);
    RUN(test_guards);
    RUN(test_stale_and_out_of_order);
    RUN(test_retry);
    RUN(test_cancel);
    return DONE();
}
