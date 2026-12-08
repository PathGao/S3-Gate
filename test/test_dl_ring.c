// cc -I components/devlink test/test_dl_ring.c components/devlink/dl_ring.c -o /tmp/test_dl_ring && /tmp/test_dl_ring
#include "check.h"
#include "dl_ring.h"
#include <string.h>

static uint8_t buf[128];

static void put(dl_ring_t *r, uint32_t ms, const char *s) { dl_ring_put(r, ms, s, strlen(s)); }

static void test_read_back(void)
{
    dl_ring_t r;
    dl_ring_init(&r, buf, sizeof buf);
    put(&r, 1, "a");
    put(&r, 2, "bb");
    dl_cursor_t c = dl_ring_oldest(&r);
    uint32_t seq, ms, lost;
    char t[16];
    CHECK(dl_ring_next(&r, &c, &seq, &ms, t, sizeof t, &lost));
    CHECK_EQ(seq, 0);
    CHECK_EQ(ms, 1);
    CHECK(strcmp(t, "a") == 0);
    CHECK(dl_ring_next(&r, &c, &seq, &ms, t, sizeof t, &lost));
    CHECK(strcmp(t, "bb") == 0);
    CHECK(!dl_ring_next(&r, &c, &seq, &ms, t, sizeof t, &lost));
    put(&r, 3, "ccc");   // 读到末尾以后再写的也能接着读
    CHECK(dl_ring_next(&r, &c, &seq, &ms, t, sizeof t, &lost));
    CHECK(strcmp(t, "ccc") == 0);
    CHECK_EQ(lost, 0);
}

// 写满以后丢最老的；落后的游标报告丢了几条，并从现存最老的接着读；跨过缓冲末尾的记录完整读回
static void test_overwrite_and_wrap(void)
{
    dl_ring_t r;
    dl_ring_init(&r, buf, sizeof buf);
    dl_cursor_t c = dl_ring_oldest(&r);
    char line[24];
    for (int i = 0; i < 20; i++) {   // 每条 10 + 12 字节，128 字节放 5 条
        snprintf(line, sizeof line, "line-%06d!!", i);
        put(&r, (uint32_t)i, line);
    }
    CHECK(r.used <= r.size);
    CHECK_EQ(r.next_seq - r.first_seq, 5);
    uint32_t seq, ms, lost;
    char t[32];
    CHECK(dl_ring_next(&r, &c, &seq, &ms, t, sizeof t, &lost));
    CHECK_EQ(lost, 15);
    CHECK_EQ(seq, 15);
    CHECK(strcmp(t, "line-000015!!") == 0);
    for (int i = 16; i < 20; i++) {
        CHECK(dl_ring_next(&r, &c, &seq, &ms, t, sizeof t, &lost));
        snprintf(line, sizeof line, "line-%06d!!", i);
        CHECK(strcmp(t, line) == 0);
        CHECK_EQ(lost, 0);
    }
    CHECK(!dl_ring_next(&r, &c, &seq, &ms, t, sizeof t, &lost));
}

static void test_truncate_to_cap(void)
{
    dl_ring_t r;
    dl_ring_init(&r, buf, sizeof buf);
    put(&r, 0, "0123456789");
    dl_cursor_t c = dl_ring_oldest(&r);
    uint32_t seq, ms, lost;
    char t[5];
    CHECK(dl_ring_next(&r, &c, &seq, &ms, t, sizeof t, &lost));
    CHECK(strcmp(t, "0123") == 0);
    CHECK(!dl_ring_next(&r, &c, &seq, &ms, t, sizeof t, &lost));   // 截断不影响游标走到下一条
}

static void test_since(void)
{
    dl_ring_t r;
    dl_ring_init(&r, buf, sizeof buf);
    put(&r, 1000, "x");
    put(&r, 5000, "y");
    put(&r, 9000, "z");
    dl_cursor_t c = dl_ring_since(&r, 10000, 6000);   // 4000 以后的
    CHECK_EQ(c.seq, 1);
    c = dl_ring_since(&r, 10000, 100000);
    CHECK_EQ(c.seq, 0);
    c = dl_ring_since(&r, 10000, 10);
    CHECK_EQ(c.seq, 3);   // 都太老：游标停在末尾
}

int main(void)
{
    RUN(test_read_back);
    RUN(test_overwrite_and_wrap);
    RUN(test_truncate_to_cap);
    RUN(test_since);
    return DONE();
}
