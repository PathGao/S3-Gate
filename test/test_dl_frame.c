// cc -I components/devlink test/test_dl_frame.c components/devlink/dl_frame.c components/devlink/dl_logq.c components/devlink/dl_ring.c -o /tmp/test_dl_frame && /tmp/test_dl_frame
#include <stdlib.h>
#include <string.h>
#include "check.h"
#include "dl_frame.h"
#include "dl_logq.h"

static void test_frame(void)
{
    uint8_t b[32];
    size_t n = dl_frame_put(b, DL_T_EVENT, 0x1234, "{}", 2);
    CHECK_EQ(n, 6);
    CHECK_EQ(b[0], 0x01);
    CHECK_EQ(b[1], 3);
    CHECK_EQ(b[2], 0x34);   // seq 小端
    CHECK_EQ(b[3], 0x12);
    CHECK(memcmp(b + 4, "{}", 2) == 0);
    CHECK_EQ(dl_frame_cap(247), 240);
    CHECK_EQ(dl_frame_cap(23), 16);
    CHECK_EQ(dl_frame_cap(7), 0);
    CHECK_EQ(dl_frame_cap(0), 0);
}

// 长时间平均不超过 4 KB/s；低优先级留余量；地图块在发时低优先级完全让路
static void test_pace(void)
{
    dl_pace_t p;
    dl_pace_init(&p, 0);
    size_t sent = 0;
    for (int64_t t = 0; t <= 10000; t += 20)   // 每 20 ms 尽量发 240 字节的帧，跑 10 秒
        while (dl_pace_take(&p, t, 240, false, false)) sent += 240;
    CHECK(sent <= (size_t)DL_RATE * 10 + DL_BURST);
    CHECK(sent >= (size_t)DL_RATE * 10 - 240);
    dl_pace_init(&p, 0);
    CHECK(!dl_pace_take(&p, 0, 240, true, true));    // 地图忙
    CHECK(dl_pace_take(&p, 0, 240, true, false));
    // 桶里只剩不到 240 + 保留量时，低优先级不发、高优先级还能发
    dl_pace_init(&p, 0);
    while (dl_pace_take(&p, 0, 100, false, false)) {}
    dl_pace_refund(&p, 400);
    CHECK(!dl_pace_take(&p, 0, 240, true, false));
    CHECK(dl_pace_take(&p, 0, 240, false, false));
}

static uint8_t RB[4096];
static char REC[DL_REC_MAX + 1];

static void put(dl_ring_t *r, uint32_t ms, const char *s) { dl_ring_put(r, ms, s, strlen(s)); }

// 取出 payload 里所有行的毫秒数（测试里正文和毫秒一一对应）
static int lines(const char *p, size_t n, uint32_t *first, uint32_t *lost)
{
    char tmp[1024];
    memcpy(tmp, p, n);
    tmp[n] = 0;
    unsigned long f, l;
    if (sscanf(tmp, "#L %lu %lu\n", &f, &l) != 2) return -1;
    *first = (uint32_t)f;
    *lost = (uint32_t)l;
    int k = 0;
    for (char *s = strchr(tmp, '\n'); s && s[1]; s = strchr(s + 1, '\n')) k++;
    return k;
}

static void test_pack_basic(void)
{
    dl_ring_t r;
    dl_ring_init(&r, RB, sizeof RB);
    dl_logq_t q, nx;
    dl_logq_init(&q, &r);
    char out[256];
    CHECK_EQ(dl_logq_pack(&q, &nx, &r, 0, out, sizeof out, REC, sizeof REC), 0);
    put(&r, 5, "I (5) a: hello");
    put(&r, 6, "W (6) b: x");
    size_t n = dl_logq_pack(&q, &nx, &r, 6, out, sizeof out, REC, sizeof REC);
    out[n] = 0;
    CHECK(strcmp(out, "#L 0 0\n5\tI (5) a: hello\n6\tW (6) b: x\n") == 0);
    // 没 commit（发失败）：再打一次是同样的内容
    size_t n2 = dl_logq_pack(&q, &nx, &r, 6, out, sizeof out, REC, sizeof REC);
    CHECK_EQ(n2, n);
    dl_logq_commit(&q, &nx);
    CHECK_EQ(dl_logq_pack(&q, &nx, &r, 6, out, sizeof out, REC, sizeof REC), 0);
}

// 一帧放不下就分帧；一条比一帧还长就截断；cap 永不越界
static void test_pack_split(void)
{
    dl_ring_t r;
    dl_ring_init(&r, RB, sizeof RB);
    dl_logq_t q, nx;
    dl_logq_init(&q, &r);
    for (int i = 0; i < 10; i++) put(&r, (uint32_t)i, "0123456789");
    char out[64];
    int total = 0, frames = 0;
    size_t n;
    while ((n = dl_logq_pack(&q, &nx, &r, 0, out, 40, REC, sizeof REC)) > 0) {
        CHECK(n <= 40);
        uint32_t f, l;
        total += lines(out, n, &f, &l);
        frames++;
        dl_logq_commit(&q, &nx);
    }
    CHECK_EQ(total, 10);
    CHECK(frames >= 5);
    char big[300];
    memset(big, 'x', sizeof big - 1);
    big[sizeof big - 1] = 0;
    put(&r, 99, big);
    n = dl_logq_pack(&q, &nx, &r, 0, out, 40, REC, sizeof REC);
    CHECK_EQ(n, 40);
    dl_logq_commit(&q, &nx);
    CHECK_EQ(dl_logq_pack(&q, &nx, &r, 0, out, 40, REC, sizeof REC), 0);
}

// 没连手机期间缓冲绕了一圈：报 lost，从最老的接着发
static void test_lost(void)
{
    static uint8_t small[200];
    dl_ring_t r;
    dl_ring_init(&r, small, sizeof small);
    dl_logq_t q, nx;
    dl_logq_init(&q, &r);
    for (int i = 0; i < 30; i++) put(&r, (uint32_t)i, "abcdefghij");   // 每条 20 字节，只留得下 10 条
    char out[512];
    size_t n = dl_logq_pack(&q, &nx, &r, 0, out, sizeof out, REC, sizeof REC);
    uint32_t f, l;
    CHECK_EQ(lines(out, n, &f, &l), 10);
    CHECK_EQ(f, 20);
    CHECK_EQ(l, 20);
}

// 标记：主游标落后时，标记前 60 秒到后 60 秒先发；之后主游标补发前面的，每条只发一次
static void test_mark_priority(void)
{
    static uint8_t big[1 << 16];
    dl_ring_t r;
    dl_ring_init(&r, big, sizeof big);
    dl_logq_t q, nx;
    dl_logq_init(&q, &r);
    // 每秒一条，0..299 秒（没连手机，没发）
    char s[16];
    for (uint32_t t = 0; t < 300; t++) { snprintf(s, sizeof s, "L%lu", (unsigned long)t); put(&r, t * 1000, s); }
    dl_logq_mark(&q, &r, 299000, 60000, 60000);
    CHECK(q.prio_on);
    CHECK_EQ(q.prio_from, 239);
    static int seen[400];
    memset(seen, 0, sizeof seen);
    char out[256];
    uint32_t order[400];
    int no = 0;
    uint32_t now = 299000;
    for (int step = 0; step < 2000; step++) {
        if (step % 5 == 0 && now < 380000) { now += 1000; snprintf(s, sizeof s, "L%lu", (unsigned long)(now / 1000)); put(&r, now, s); }
        dl_logq_tidy(&q, &r, now);
        size_t n = dl_logq_pack(&q, &nx, &r, now, out, sizeof out, REC, sizeof REC);
        if (!n) continue;
        dl_logq_commit(&q, &nx);
        out[n] = 0;
        for (char *p = strchr(out, '\n'); p && p[1]; p = strchr(p + 1, '\n')) {
            unsigned long ms;
            sscanf(p + 1, "%lu", &ms);
            seen[ms / 1000]++;
            order[no++] = (uint32_t)(ms / 1000);
        }
    }
    int dup = 0, miss = 0;
    for (uint32_t t = 0; t <= now / 1000; t++) { if (seen[t] > 1) dup++; if (seen[t] == 0) miss++; }
    CHECK_EQ(dup, 0);
    CHECK_EQ(miss, 0);
    CHECK_EQ(order[0], 239);   // 先发标记前 60 秒那条
    // 标记时已有的窗口日志（239..299）都在补发 0..238 之前发；之后窗口里新来的日志也不排在积压后面
    int pos0 = -1, pos299 = -1;
    for (int i = 0; i < no; i++) { if (order[i] == 0) pos0 = i; if (order[i] == 299) pos299 = i; }
    CHECK(pos299 >= 0 && pos0 > pos299);
    CHECK(!q.prio_on && !q.skip_on);
}

// 主游标已经跟上（一直连着手机）：标记不开优先段
static void test_mark_when_current(void)
{
    dl_ring_t r;
    dl_ring_init(&r, RB, sizeof RB);
    dl_logq_t q, nx;
    dl_logq_init(&q, &r);
    put(&r, 1000, "a");
    char out[128];
    dl_logq_pack(&q, &nx, &r, 1000, out, sizeof out, REC, sizeof REC);
    dl_logq_commit(&q, &nx);
    dl_logq_mark(&q, &r, 1000, 60000, 60000);
    CHECK(!q.prio_on);
}

// 两次标记：第一段发完、主游标还没补到时又标记，两段并成一段跳过；全程每条恰好发一次
static void test_mark_twice(void)
{
    static uint8_t big[1 << 16];
    dl_ring_t r;
    dl_ring_init(&r, big, sizeof big);
    dl_logq_t q, nx;
    dl_logq_init(&q, &r);
    char s[16], out[64];
    for (uint32_t t = 0; t < 200; t++) { snprintf(s, sizeof s, "L%lu", (unsigned long)t); put(&r, t * 1000, s); }
    dl_logq_mark(&q, &r, 199000, 10000, 0);
    static int seen[300];
    memset(seen, 0, sizeof seen);
    uint32_t now = 199000;
    bool second = false;
    for (int step = 0; step < 3000; step++) {
        if (!second && q.skip_on) {   // 第一段刚收尾
            for (uint32_t t = 200; t < 230; t++) { snprintf(s, sizeof s, "L%lu", (unsigned long)t); put(&r, t * 1000, s); }
            now = 229000;
            dl_logq_mark(&q, &r, now, 5000, 0);
            CHECK(q.prio_on);
            CHECK_EQ(q.prio_from, 189);   // 接着第一段的起点
            second = true;
        }
        dl_logq_tidy(&q, &r, now);
        size_t n = dl_logq_pack(&q, &nx, &r, now, out, sizeof out, REC, sizeof REC);
        if (!n) continue;
        dl_logq_commit(&q, &nx);
        out[n] = 0;
        for (char *p = strchr(out, '\n'); p && p[1]; p = strchr(p + 1, '\n')) {
            unsigned long ms;
            sscanf(p + 1, "%lu", &ms);
            seen[ms / 1000]++;
        }
    }
    CHECK(second);
    int bad = 0;
    for (int t = 0; t < 230; t++) if (seen[t] != 1) bad++;
    CHECK_EQ(bad, 0);
}

int main(void)
{
    RUN(test_frame);
    RUN(test_pace);
    RUN(test_pack_basic);
    RUN(test_pack_split);
    RUN(test_lost);
    RUN(test_mark_priority);
    RUN(test_mark_when_current);
    RUN(test_mark_twice);
    return DONE();
}
