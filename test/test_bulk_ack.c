// 主机上跑：cc -I main test/test_bulk_ack.c main/bulk_ack.c -o /tmp/t && /tmp/t
// 地图帧解压挪到工作任务以后「合格才回 K」的语义（main/bulk_ack.h）
#include <stdio.h>
#include <string.h>
#include "bulk_ack.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(void)
{
    bulk_ack_t a = {0};
    bulk_ack_reset(&a);
    uint8_t t, id;

    // 收齐交出去：在解的时候来重复片不回 K（以前同步解完才会走到重复片，现在要挡住）
    uint32_t g = bulk_ack_judging(&a, 5, 7);
    CHECK(!bulk_ack_dup(&a, 5, 7));
    CHECK(bulk_ack_dup(&a, 2, 1));               // 别的类型不受影响
    // 合格：回 K；之后的重复片照旧再回 K
    CHECK(bulk_ack_done(&a, 5, 7, g, true) == BA_SEND_K);
    CHECK(bulk_ack_dup(&a, 5, 7));

    // 不合格：要 drop、不回 K
    g = bulk_ack_judging(&a, 3, 2);
    CHECK(bulk_ack_done(&a, 3, 2, g, false) == BA_DROP);
    CHECK(bulk_ack_done(&a, 3, 2, g, true) == BA_NONE);   // 同一份不判两次

    // 解的时候这一类型来了新编号：旧结果不管（不回旧 K、不清新一份）
    g = bulk_ack_judging(&a, 5, 8);
    uint32_t g2 = bulk_ack_judging(&a, 5, 9);
    CHECK(bulk_ack_done(&a, 5, 8, g, true) == BA_NONE);
    CHECK(bulk_ack_done(&a, 5, 9, g2, false) == BA_DROP);

    // 断开重连：上一次连接的结果回来不认
    g = bulk_ack_judging(&a, 2, 4);
    bulk_ack_reset(&a);
    CHECK(bulk_ack_done(&a, 2, 4, g, true) == BA_NONE);

    // K 没发出去：欠着，tick 补；补上了就不欠
    g = bulk_ack_judging(&a, 5, 11);
    CHECK(bulk_ack_done(&a, 5, 11, g, true) == BA_SEND_K);
    bulk_ack_sent(&a, 5, 11, false);
    CHECK(bulk_ack_owed(&a, 4, &t, &id) && t == 5 && id == 11);
    CHECK(!bulk_ack_owed(&a, 0, &t, &id));
    bulk_ack_sent(&a, 5, 11, true);
    CHECK(!bulk_ack_owed(&a, 4, &t, &id));
    // 欠着的时候来了新一份：不再补旧的
    bulk_ack_sent(&a, 5, 11, false);
    bulk_ack_judging(&a, 5, 12);
    CHECK(!bulk_ack_owed(&a, 4, &t, &id));
    // 断开清掉欠账
    g = bulk_ack_judging(&a, 2, 5);
    bulk_ack_done(&a, 2, 5, g, true);
    bulk_ack_sent(&a, 2, 5, false);
    bulk_ack_reset(&a);
    CHECK(!bulk_ack_owed(&a, 1, &t, &id));
    // 非法类型
    CHECK(bulk_ack_done(&a, 0, 1, a.gen, true) == BA_NONE);
    CHECK(bulk_ack_dup(&a, 9, 1));

    // ---- 缺片回报（能力位 17）----
    {
        bulk_ack_t b = {0};
        bulk_ack_reset(&b);
        int64_t w;
        // 中间的片：不马上报，停 300 ms 才报
        CHECK(!bulk_miss_chunk(&b, 3, false, 1000));
        CHECK(!bulk_miss_idle(&b, 3, 1100, &w) && w == 200);
        CHECK(bulk_miss_idle(&b, 3, 1300, &w));
        bulk_miss_sent(&b, 3, 1300);
        // 报过以后没来新片：不再报（老 App 不补，不能一直发）
        CHECK(!bulk_miss_idle(&b, 3, 5000, &w) && w == 0);
        // 最后一片到了还缺：马上报；但离上次回报不到 250 ms 时等
        CHECK(bulk_miss_chunk(&b, 3, true, 2000));
        bulk_miss_sent(&b, 3, 2000);
        CHECK(!bulk_miss_chunk(&b, 3, true, 2100));
        CHECK(!bulk_miss_idle(&b, 3, 2200, &w) && w == 200);   // 停 300 ms 算到 2400
        CHECK(bulk_miss_idle(&b, 3, 2400, &w));
        // 收齐：清掉，不再报
        bulk_miss_clear(&b, 3);
        CHECK(!bulk_miss_idle(&b, 3, 9000, &w));
        // 别的类型互不影响；断开清账
        CHECK(!bulk_miss_chunk(&b, 5, false, 3000));
        bulk_ack_reset(&b);
        CHECK(!bulk_miss_idle(&b, 5, 9000, &w));
        CHECK(!bulk_miss_chunk(&b, 0, true, 1) && !bulk_miss_idle(&b, 9, 1, &w));

        // 格式：缺 2、5–7、9（共 10 片）
        uint8_t bits[2] = {0, 0};
        for (int i = 0; i < 10; i++)
            if (i != 2 && !(i >= 5 && i <= 7) && i != 9) bits[i >> 3] |= 1u << (i & 7);
        char out[64];
        int n = bulk_miss_fmt(out, sizeof out, 5, 200, 10, bits);
        CHECK(n == (int)strlen(out) && strcmp(out, "G,MN,5,200,10,2,5-7,9") == 0);
        // 放不下就截掉后面的段，前面的照报
        n = bulk_miss_fmt(out, 18, 5, 200, 10, bits);
        CHECK(n > 0 && strcmp(out, "G,MN,5,200,10,2") == 0);
        // 连一段都放不下、或不缺片：不发
        CHECK(bulk_miss_fmt(out, 14, 5, 200, 10, bits) == 0);
        uint8_t full[2] = {0xFF, 0x03};
        CHECK(bulk_miss_fmt(out, sizeof out, 5, 200, 10, full) == 0);
        // 第 0 片和最后一片都缺
        uint8_t mid[1] = {0x06};   // 4 片只收到 1、2
        CHECK(bulk_miss_fmt(out, sizeof out, 2, 1, 4, mid) > 0 && strcmp(out, "G,MN,2,1,4,0,3") == 0);
    }

    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
