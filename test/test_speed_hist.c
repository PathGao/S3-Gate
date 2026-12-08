// 主机上跑：cc -I main test/test_speed_hist.c main/speed_hist.c -o /tmp/t && /tmp/t
#include "check.h"
#include "speed_hist.h"

static speed_hist_t h;

static void empty(void)
{
    speed_hist_reset(&h);
    float a, m;
    CHECK(!speed_hist_stats(&h, 100000, &m, &a));
    CHECK(!speed_hist_at(&h, 100000, 0, &a, &m));
    // 只有瞬时最高、没有每秒样本的格子不算数据
    speed_hist_peak(&h, 50, 100000);
    CHECK(!speed_hist_stats(&h, 100000, &m, &a));
    CHECK(!speed_hist_at(&h, 100000, 0, &a, NULL));
}

static void one_bucket(void)
{
    speed_hist_reset(&h);
    // 同一格 5 秒：10 20 30 40 50，平均 30；中间收到过一次 61 的瞬时车速
    for (int i = 0; i < 5; i++) speed_hist_add(&h, 10.0f * (i + 1), 100000 + i * 1000);
    speed_hist_peak(&h, 61, 102500);
    float a, m;
    CHECK(speed_hist_at(&h, 104999, 0, &a, &m));
    CHECK_NEAR(a, 30, 1e-4);
    CHECK_NEAR(m, 61, 1e-4);
    CHECK(speed_hist_stats(&h, 104999, &m, &a));
    CHECK_NEAR(m, 61, 1e-4);
    CHECK_NEAR(a, 30, 1e-4);
    // 下一格开始：age 1 是刚才那格，age 0 空
    CHECK(speed_hist_at(&h, 105000, 1, &a, NULL));
    CHECK(!speed_hist_at(&h, 105000, 0, &a, NULL));
}

static void window(void)
{
    speed_hist_reset(&h);
    // 每秒一个样本，连续 7 分钟，车速 = 分钟数 × 10
    for (int s = 0; s < 420; s++) speed_hist_add(&h, (s / 60) * 10.0f, (int64_t)s * 1000);
    int64_t now = 419 * 1000;
    float a, m;
    CHECK(speed_hist_stats(&h, now, &m, &a));
    CHECK_NEAR(m, 60, 1e-4);   // 最后一分钟 60
    // 窗口 = 最近 60 格：419 秒在第 83 格，窗口从第 24 格（120 秒）起，2–6 分钟各 60 个样本
    CHECK_NEAR(a, (20 + 30 + 40 + 50 + 60) / 5.0, 1e-3);
    // 最老一格（age 59）是 120–125 秒，车速 20
    CHECK(speed_hist_at(&h, now, 59, &a, NULL));
    CHECK_NEAR(a, 20, 1e-4);
    CHECK(!speed_hist_at(&h, now, 60, &a, NULL));
    // 环形覆盖：老格子被新格子顶掉，不会算进来
    CHECK(!speed_hist_at(&h, now, -1, &a, NULL));
}

static void gap(void)
{
    speed_hist_reset(&h);
    // 0–30 秒有车速，30–60 秒没有（不调 add），60–90 秒又有
    for (int s = 0; s < 30; s++) speed_hist_add(&h, 20, s * 1000);
    for (int s = 60; s < 90; s++) speed_hist_add(&h, 40, s * 1000);
    int64_t now = 89 * 1000;
    float a, m;
    CHECK(speed_hist_at(&h, now, 0, &a, NULL));
    CHECK(!speed_hist_at(&h, now, 6, &a, NULL));   // 55–60 秒那格空
    CHECK(speed_hist_at(&h, now, 12, &a, NULL));   // 25–30 秒有
    CHECK_NEAR(a, 20, 1e-4);
    CHECK(speed_hist_stats(&h, now, &m, &a));
    CHECK_NEAR(a, 30, 1e-4);
    // 很久以后（超过 5 分钟没新数据）：全部过期
    CHECK(!speed_hist_stats(&h, now + 301000, &m, &a));
}

int main(void)
{
    RUN(empty);
    RUN(one_bucket);
    RUN(window);
    RUN(gap);
    return DONE();
}
