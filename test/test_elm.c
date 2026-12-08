// 主机上跑：cc -I main test/test_elm.c main/elm.c -o /tmp/t && /tmp/t
// ELM327 回包分帧、分类、Mode 01 解析、PID 换算、支持表
#include <string.h>
#include "check.h"
#include "elm.h"

static char frames[8][ELM_FRAME_MAX];
static int nframes;
static void grab(const char *t, void *ctx)
{
    (void)ctx;
    if (nframes < 8) strcpy(frames[nframes], t);
    nframes++;
}

static void feed(elm_rx_t *r, const char *s) { elm_rx_feed(r, (const uint8_t *)s, strlen(s), grab, NULL); }

static void test_framer(void)
{
    elm_rx_t r;
    elm_rx_reset(&r);
    nframes = 0;
    // 一条回包分三包到
    feed(&r, "410C");
    feed(&r, "1AF8\r");
    CHECK_EQ(nframes, 0);
    feed(&r, "\r>");
    CHECK_EQ(nframes, 1);
    CHECK(strcmp(frames[0], "410C1AF8\r\r") == 0);
    // 一包里两帧，夹着 0x00
    nframes = 0;
    const uint8_t two[] = {'O', 'K', '\r', '>', 0, 'E', 'L', 'M', '3', '2', '7', '\r', '>'};
    CHECK_EQ(elm_rx_feed(&r, two, sizeof two, grab, NULL), 2);
    CHECK(strcmp(frames[0], "OK\r") == 0);
    CHECK(strcmp(frames[1], "ELM327\r") == 0);
    // 超长：交出来判成乱码
    nframes = 0;
    for (int i = 0; i < ELM_FRAME_MAX + 50; i++) feed(&r, "A");
    feed(&r, ">");
    CHECK_EQ(nframes, 1);
    CHECK_EQ(elm_classify(frames[0]), ELM_R_GARBLE);
    // 之后照常
    nframes = 0;
    feed(&r, "OK>");
    CHECK(strcmp(frames[0], "OK") == 0);
}

static void test_classify(void)
{
    CHECK_EQ(elm_classify("OK\r\r"), ELM_R_OK);
    CHECK_EQ(elm_classify("ATE0\rOK\r"), ELM_R_OK);   // 回显还开着时
    CHECK_EQ(elm_classify("NO DATA\r"), ELM_R_NODATA);
    CHECK_EQ(elm_classify("SEARCHING...\r410C1AF8\r"), ELM_R_DATA);
    CHECK_EQ(elm_classify("SEARCHING...\rUNABLE TO CONNECT\r"), ELM_R_ERROR);
    CHECK_EQ(elm_classify("SEARCHING...\r"), ELM_R_EMPTY);
    CHECK_EQ(elm_classify("BUS INIT: ...ERROR\r"), ELM_R_ERROR);
    CHECK_EQ(elm_classify("BUS INIT: ...OK\r4100BE3EB811\r"), ELM_R_DATA);
    CHECK_EQ(elm_classify("CAN ERROR\r"), ELM_R_ERROR);
    CHECK_EQ(elm_classify("BUFFER FULL\r"), ELM_R_ERROR);
    CHECK_EQ(elm_classify("?\r"), ELM_R_UNKNOWN);
    CHECK_EQ(elm_classify("STOPPED\r"), ELM_R_STOPPED);
    CHECK_EQ(elm_classify("\r\rELM327 v2.3\r\r"), ELM_R_BANNER);
    CHECK_EQ(elm_classify("410C1AF8\rELM327 v2.3\r"), ELM_R_BANNER);   // 回包中途适配器重启
    CHECK_EQ(elm_classify("12.6V\r"), ELM_R_TEXT);
    CHECK_EQ(elm_classify("A6\r"), ELM_R_TEXT);
    CHECK_EQ(elm_classify("41 0C 1A F8\r"), ELM_R_DATA);   // 带空格（ATS1）
    CHECK_EQ(elm_classify("\x01\x9c\xff\r"), ELM_R_GARBLE);
    CHECK_EQ(elm_classify("410C1\r"), ELM_R_GARBLE);        // 半截
    CHECK_EQ(elm_classify("\r\r"), ELM_R_EMPTY);
    CHECK_EQ(elm_classify(""), ELM_R_EMPTY);
}

static const elm_val_t *find(const elm_val_t *v, int n, uint8_t pid)
{
    for (int i = 0; i < n; i++)
        if (v[i].pid == pid) return &v[i];
    return NULL;
}

static void test_parse(void)
{
    elm_val_t v[8];
    int n = elm_parse_01("410C1AF8\r", v, 8);
    CHECK_EQ(n, 1);
    CHECK_EQ(elm_rpm(v[0].d), 1726);
    n = elm_parse_01("41 0C 1A F8\r", v, 8);
    CHECK_EQ(n, 1);
    // 合并请求 010C0D
    n = elm_parse_01("410C1AF80D32\r", v, 8);
    CHECK_EQ(n, 2);
    CHECK_EQ(elm_rpm(find(v, n, 0x0C)->d), 1726);
    CHECK_EQ(elm_kmh(find(v, n, 0x0D)->d), 50);
    // 两个电脑回答：取第一个
    n = elm_parse_01("410C1AF8\r410C0000\r", v, 8);
    CHECK_EQ(n, 1);
    CHECK_EQ(elm_rpm(v[0].d), 1726);
    // 支持表：各家按位或
    n = elm_parse_01("SEARCHING...\r4100BE3EB811\r410080000001\r", v, 8);
    CHECK_EQ(n, 1);
    CHECK_EQ(elm_bm_word(&v[0]), 0xBE3EB811u | 0x80000001u);
    // CAN 多帧：首行字节数，片段按序号拼，末尾填充截掉
    n = elm_parse_01("008\r0:410C0FA00D3C\r1:055A0000000000\r", v, 8);
    CHECK_EQ(n, 3);
    CHECK_EQ(elm_rpm(find(v, n, 0x0C)->d), 1000);
    CHECK_EQ(elm_kmh(find(v, n, 0x0D)->d), 60);
    CHECK_EQ(elm_temp(find(v, n, 0x05)->d), 50);
    // 没有数据、否定回答、乱码、截断
    CHECK_EQ(elm_parse_01("NO DATA\r", v, 8), 0);
    CHECK_EQ(elm_parse_01("7F0112\r", v, 8), 0);
    CHECK_EQ(elm_parse_01("\x01zz\r#!\r", v, 8), 0);
    CHECK_EQ(elm_parse_01("410C1A\r", v, 8), 0);       // 转速要 2 字节，只来了 1 个
    CHECK_EQ(elm_parse_01("410C1AF80D\r", v, 8), 1);   // 车速那段截断：转速照收
    // 乱码行夹在中间：好行照收
    n = elm_parse_01("\x02\x03\r41057B\r", v, 8);
    CHECK_EQ(n, 1);
    CHECK_EQ(elm_temp(v[0].d), 83);
}

static void test_decode(void)
{
    uint8_t d[4] = {0xFF};
    CHECK_EQ(elm_pct(d), 100);
    d[0] = 0;
    CHECK_EQ(elm_pct(d), 0);
    d[0] = 128;
    CHECK_EQ(elm_pct(d), 50);
    d[0] = 0;
    CHECK_EQ(elm_temp(d), -40);
    uint8_t v[2] = {0x32, 0x00};
    CHECK_NEAR(elm_ecu_volt(v), 12.8, 1e-4);
    uint8_t g[4] = {0x02, 0x30, 0x0B, 0xB8};
    CHECK_EQ(elm_gear_a4(g), '3');
    g[0] = 0x01;   // 只有齿比有效
    CHECK_EQ(elm_gear_a4(g), 0);
    g[0] = 0x02;
    g[1] = 0x00;   // 档位 0：不当 N
    CHECK_EQ(elm_gear_a4(g), 0);
    uint8_t o[4] = {0x00, 0x01, 0xE2, 0x40};
    CHECK_NEAR(elm_odo_km(o), 12345.6, 0.01);
    g[1] = 0xA0;   // 10 档以上没字符
    CHECK_EQ(elm_gear_a4(g), 0);

    float f = 0;
    CHECK(elm_parse_volt("12.6V\r", &f));
    CHECK_NEAR(f, 12.6, 1e-4);
    CHECK(elm_parse_volt("ATRV\r14.1V\r", &f));
    CHECK_NEAR(f, 14.1, 1e-4);
    CHECK(!elm_parse_volt("?\r", &f));
    CHECK(!elm_parse_volt("410C1AF8\r", &f));
    CHECK_EQ(elm_parse_proto("A6\r"), 6);
    CHECK_EQ(elm_parse_proto("7\r"), 7);
    CHECK_EQ(elm_parse_proto("?\r"), 0);
}

static void test_bitmap(void)
{
    uint32_t bm[ELM_BM_N] = {0xBE3EB811};
    CHECK(elm_pid_supported(bm, 0x01));
    CHECK(!elm_pid_supported(bm, 0x02));
    CHECK(elm_pid_supported(bm, 0x05));
    CHECK(elm_pid_supported(bm, 0x0C));
    CHECK(elm_pid_supported(bm, 0x0D));
    CHECK(elm_pid_supported(bm, 0x11));
    CHECK(elm_pid_supported(bm, 0x20));   // 有下一张表
    CHECK(!elm_pid_supported(bm, 0x2F));  // 下一张表还没读
    CHECK(!elm_pid_supported(bm, 0x00));
    bm[5] = 1u << (31 - (0xA4 - 0xA1));
    CHECK(elm_pid_supported(bm, 0xA4));
    CHECK(!elm_pid_supported(bm, 0xE1));
}

int main(void)
{
    RUN(test_framer);
    RUN(test_classify);
    RUN(test_parse);
    RUN(test_decode);
    RUN(test_bitmap);
    return DONE();
}
