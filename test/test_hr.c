// 主机上跑：cc -I main test/test_hr.c main/hr.c main/pwr.c -lm -o /tmp/test_hr && /tmp/test_hr
// 心率带（0x2A37）和功率计（0x2A63）的解析、心率区间、3 秒平均功率和左右平衡。
#include "check.h"
#include "hr.h"
#include "pwr.h"

static void test_hr_parse(void)
{
    int bpm = 0;
    const uint8_t u8[] = {0x00, 72};
    CHECK(hr_parse(u8, sizeof u8, &bpm) && bpm == 72);
    const uint8_t u16[] = {0x01, 0x2C, 0x01};          // 300，u16 小端
    CHECK(hr_parse(u16, sizeof u16, &bpm) && bpm == 300);
    const uint8_t with_rr[] = {0x10, 140, 0x00, 0x04};  // 带 RR 间期也照样读
    CHECK(hr_parse(with_rr, sizeof with_rr, &bpm) && bpm == 140);
    const uint8_t zero[] = {0x00, 0};                   // 没戴好
    CHECK(!hr_parse(zero, sizeof zero, &bpm));
    CHECK(!hr_parse(u16, 2, &bpm));                     // 说是 u16 却只有 1 字节
    CHECK(!hr_parse(u8, 1, &bpm));
}

static void test_hr_zone(void)
{
    CHECK_EQ(hr_zone(150, 0), 0);                       // 没填最大心率
    CHECK_EQ(hr_zone(0, 190), 0);
    CHECK_EQ(hr_zone(113, 190), 1);                     // 59.5 %
    CHECK_EQ(hr_zone(114, 190), 2);                     // 正好 60 %
    CHECK_EQ(hr_zone(132, 190), 2);
    CHECK_EQ(hr_zone(133, 190), 3);
    CHECK_EQ(hr_zone(152, 190), 4);
    CHECK_EQ(hr_zone(170, 190), 4);
    CHECK_EQ(hr_zone(171, 190), 5);
    CHECK_EQ(hr_zone(200, 190), 5);
}

static void test_pwr_parse(void)
{
    pwr_meas_t m;
    const uint8_t plain[] = {0x00, 0x00, 0xFA, 0x00};             // 250 W
    CHECK(pwr_parse(plain, sizeof plain, &m) && m.power_w == 250 && !m.has_bal);
    const uint8_t bal[] = {0x03, 0x00, 0x2C, 0x01, 98};          // 300 W，左 49 %
    CHECK(pwr_parse(bal, sizeof bal, &m) && m.power_w == 300 && m.has_bal && m.bal_left == 49);
    const uint8_t bal_unknown[] = {0x01, 0x00, 0x64, 0x00, 101};  // 参考未知：功率计不知道是哪条腿，不当成左腿
    CHECK(pwr_parse(bal_unknown, sizeof bal_unknown, &m) && m.power_w == 100 && !m.has_bal);
    const uint8_t bal_round[] = {0x03, 0x00, 0x64, 0x00, 101};    // 参考左腿，50.5 % 四舍五入
    CHECK(pwr_parse(bal_round, sizeof bal_round, &m) && m.has_bal && m.bal_left == 51);
    const uint8_t bal_short[] = {0x01, 0x00, 0x64, 0x00};         // 说有平衡却没有
    CHECK(!pwr_parse(bal_short, sizeof bal_short, &m));
    const uint8_t neg[] = {0x00, 0x00, 0xF6, 0xFF};               // -10 W 当 0
    CHECK(pwr_parse(neg, sizeof neg, &m) && m.power_w == 0);
    const uint8_t extra[] = {0x20, 0x00, 0xC8, 0x00, 1, 2, 3, 4}; // 其他标志位带的字段不影响功率
    CHECK(pwr_parse(extra, sizeof extra, &m) && m.power_w == 200);
    CHECK(!pwr_parse(plain, 3, &m));
}

static void test_pwr_avg(void)
{
    pwr_calc_t c;
    pwr_reset(&c);
    CHECK_EQ(pwr_avg3(&c, 0), 0);
    CHECK_EQ(pwr_bal(&c, 0), 0);
    pwr_meas_t m = {.power_w = 200};
    pwr_feed(&c, &m, 1000);
    m.power_w = 300;
    pwr_feed(&c, &m, 2000);
    m.power_w = 400;
    m.has_bal = true;
    m.bal_left = 48;
    pwr_feed(&c, &m, 3000);
    CHECK_EQ(pwr_avg3(&c, 3000), 300);                  // 三条都在 3 秒内
    CHECK_EQ(pwr_avg3(&c, 4500), 350);                  // 1000 那条出窗了
    CHECK_EQ(pwr_bal(&c, 4500), 48);
    CHECK_EQ(pwr_avg3(&c, 6000), 0);                    // 停发 3 秒：0
    CHECK_EQ(pwr_bal(&c, 6000), 0);
    for (int i = 0; i < 20; i++) {                      // 环形缓冲绕回
        m.power_w = 100 + i;
        pwr_feed(&c, &m, 10000 + i * 250);
    }
    // 3 秒窗里有 12 条，缓冲只留最近 8 条：112..119，平均 115.5 四舍五入
    CHECK_EQ(pwr_avg3(&c, 14750 + 1), 116);
}

int main(void)
{
    RUN(test_hr_parse);
    RUN(test_hr_zone);
    RUN(test_pwr_parse);
    RUN(test_pwr_avg);
    return DONE();
}
