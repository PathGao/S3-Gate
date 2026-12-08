// 主机上跑：cc -I main test/test_music_spec.c main/music_spec.c main/s3ext.c main/climb_view.c main/motonav.c -lm -o /tmp/t && /tmp/t
// 音乐频谱（main/music_spec.h）：频段压缩、#SV 编解码往返、能力位新老组合、来源切换、超时落回平线
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "check.h"
#include "music_spec.h"
#include "motonav.h"
#include "s3ext.h"

#define RATE 16000
#define N 512

static void sine(int16_t *pcm, int n, float hz, float amp)
{
    for (int i = 0; i < n; i++) pcm[i] = (int16_t)(amp * 32767 * sinf(2 * 3.14159265f * hz * i / RATE));
}

static int loudest(const float *b, int nb)
{
    int m = 0;
    for (int j = 1; j < nb; j++)
        if (b[j] > b[m]) m = j;
    return m;
}

// 第 j 段的上下沿（同 ms_bands）
static void edges(int j, int nb, float hi, float *lo_f, float *hi_f)
{
    *lo_f = MS_F_LO * powf(hi / MS_F_LO, (float)j / nb);
    *hi_f = MS_F_LO * powf(hi / MS_F_LO, (float)(j + 1) / nb);
}

// ---- 频段压缩：正弦落在它频率所在的那一段，对数分段 ----
static void test_bands(void)
{
    static int16_t pcm[N];
    static float re[N], im[N], mag[N / 2 + 1];
    float band[MS_BANDS], bin = (float)RATE / N, hi = MS_F_HI;
    const float freqs[] = {80, 150, 440, 1000, 2500, 6000};
    for (size_t f = 0; f < sizeof freqs / sizeof freqs[0]; f++) {
        sine(pcm, N, freqs[f], 0.5f);
        ms_fft_mag(pcm, N, re, im, mag);
        // 满幅的一半：峰值约 N/4 * 0.5
        int k = (int)lroundf(freqs[f] / bin);
        CHECK_NEAR(mag[k] > mag[k + 1] ? mag[k] : mag[k + 1], N / 4 * 0.5, N / 4 * 0.5 * 0.4);
        ms_bands(mag, N / 2 + 1, bin, MS_BANDS, band);
        int j = loudest(band, MS_BANDS);
        float lo_f, hi_f;
        edges(j, MS_BANDS, hi, &lo_f, &hi_f);
        // 落在这一段，或者紧挨着（汉宁窗主瓣两个点宽，段边上的频率会漏进邻段）
        CHECK(freqs[f] >= lo_f - 2 * bin && freqs[f] <= hi_f + 2 * bin);
    }
    // 对数分段：每段上下沿之比一样
    float a0, b0, a1, b1;
    edges(0, MS_BANDS, hi, &a0, &b0);
    edges(MS_BANDS - 1, MS_BANDS, hi, &a1, &b1);
    CHECK_NEAR(b0 / a0, b1 / a1, 1e-3);
    CHECK_NEAR(a0, MS_F_LO, 1e-3);
    CHECK_NEAR(b1, MS_F_HI, 0.5);
    // 频率高过奈奎斯特时上沿收到最高的 FFT 点
    float m8[33];
    for (int i = 0; i < 33; i++) m8[i] = 1;
    float b8[MS_BANDS];
    ms_bands(m8, 33, 125, MS_BANDS, b8);   // 0..4000 Hz
    for (int j = 0; j < MS_BANDS; j++) CHECK_NEAR(b8[j], 1, 1e-5);
}

// ---- 自动增益和平滑：安静全 0；上升快、下降慢；整体变小 20 dB 后慢慢放大回来 ----
static void test_agc(void)
{
    static int16_t pcm[N];
    static float re[N], im[N], mag[N / 2 + 1];
    float band[MS_BANDS];
    uint8_t out[MS_BANDS];
    ms_agc_t a;
    ms_agc_init(&a, -20);
    memset(pcm, 0, sizeof pcm);
    ms_fft_mag(pcm, N, re, im, mag);
    ms_bands(mag, N / 2 + 1, (float)RATE / N, MS_BANDS, band);
    CHECK(!ms_agc_step(&a, band, MS_BANDS, 0.05f, out));
    for (int j = 0; j < MS_BANDS; j++) CHECK_EQ(out[j], 0);

    sine(pcm, N, 1000, 0.3f);
    ms_fft_mag(pcm, N, re, im, mag);
    ms_bands(mag, N / 2 + 1, (float)RATE / N, MS_BANDS, band);
    int j = loudest(band, MS_BANDS);
    ms_agc_step(&a, band, MS_BANDS, 0.05f, out);
    CHECK(out[j] > 200);   // 一帧就上去（上升时间常数 30 ms）
    for (int i = 0; i < 10; i++) ms_agc_step(&a, band, MS_BANDS, 0.05f, out);
    CHECK(out[j] >= 250);
    // 停了：一帧落不完（下降 180 ms），1 秒后归零
    memset(pcm, 0, sizeof pcm);
    ms_fft_mag(pcm, N, re, im, mag);
    float quiet[MS_BANDS];
    ms_bands(mag, N / 2 + 1, (float)RATE / N, MS_BANDS, quiet);
    ms_agc_step(&a, quiet, MS_BANDS, 0.05f, out);
    CHECK(out[j] > 120 && out[j] < 250);
    for (int i = 0; i < 20; i++) ms_agc_step(&a, quiet, MS_BANDS, 0.05f, out);
    CHECK_EQ(out[j], 0);
    CHECK_EQ(a.lvl[j], 0);
    // 小 20 dB：刚变小时矮一截，过几秒自动增益跟上来
    ms_agc_init(&a, -20);
    for (int i = 0; i < 20; i++) ms_agc_step(&a, band, MS_BANDS, 0.05f, out);
    float soft[MS_BANDS];
    for (int k = 0; k < MS_BANDS; k++) soft[k] = band[k] * 0.1f;
    for (int i = 0; i < 4; i++) ms_agc_step(&a, soft, MS_BANDS, 0.05f, out);
    int early = out[j];
    for (int i = 0; i < 80; i++) ms_agc_step(&a, soft, MS_BANDS, 0.05f, out);
    CHECK(early < 200);
    CHECK(out[j] > early + 40);
}

// ---- #SV 编解码往返 ----
static void test_codec(void)
{
    uint8_t v[MS_MAX], back[MS_MAX];
    char buf[96];
    for (int n = 1; n <= MS_MAX; n++) {
        for (int i = 0; i < n; i++) v[i] = (uint8_t)(i * 37 + n * 11);
        int len = music_spec_fmt(buf, sizeof buf, v, n);
        CHECK(len == (int)strlen(buf));
        CHECK(music_spec_is_msg((const uint8_t *)buf, len));
        CHECK_EQ(music_spec_parse((const uint8_t *)buf, len, back), n);
        CHECK(memcmp(v, back, n) == 0);
    }
    uint8_t s16[16] = {0, 255, 16, 15, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 170, 85};
    int len = music_spec_fmt(buf, sizeof buf, s16, 16);
    CHECK(strcmp(buf, "#SV,16,00FF100F0102030405060708090AAA55") == 0);
    CHECK_EQ(len, 39);   // 带宽：16 段一条 39 字节
    // 小写、首尾空白也认
    CHECK_EQ(music_spec_parse((const uint8_t *)"  #SV,2,aBff\r\n", 14, back), 2);
    CHECK(back[0] == 0xAB && back[1] == 0xFF);
    // 不合法的整条丢掉
    static const char *bad[] = {"#SV,0,", "#SV,33,00", "#SV,2,ABC", "#SV,2,ABCDE", "#SV,2,ABXY", "#SV,,AB", "#SV2,AB",
                                "#SV,1", "#SV,-1,AB", "#SV,1,A", "#SV,0001,AB"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        CHECK_EQ(music_spec_parse((const uint8_t *)bad[i], strlen(bad[i]), back), -1);
    CHECK(!music_spec_is_msg((const uint8_t *)"#SP,1,2,3", 9));
    CHECK(!music_spec_is_msg((const uint8_t *)"#SV", 3));
    CHECK_EQ(music_spec_fmt(buf, sizeof buf, v, 0), -1);
    CHECK_EQ(music_spec_fmt(buf, sizeof buf, v, 33), -1);
    CHECK_EQ(music_spec_fmt(buf, 20, v, 16), -1);
}

// ---- 能力位：新老 App × 新老固件 ----
// App 的规则（core/phone/Spectrum.kt SpecGate）：仪表 G,H 能力位 16 置位才发 #SV
#define OLD_CAPS 0xc0efu
static bool app_sends(bool new_app, unsigned caps) { return new_app && (caps & S3_CAP_SPEC); }
// 仪表收到一条消息：新固件先给 music_spec，老固件没有这一步，直接进 s3ext（老解析器）
static bool fw_takes(bool new_fw, const char *msg, ride_state_t *s, int64_t now)
{
    const uint8_t *p = (const uint8_t *)msg;
    size_t n = strlen(msg);
    if (new_fw && music_spec_is_msg(p, n)) {
        uint8_t v[MS_MAX];
        int k = music_spec_parse(p, n, v);
        return k > 0 && music_spec_apply(s, MS_SRC_PHONE, v, k, now);
    }
    if (s3ext_is_ext(p, n)) {
        s3_msg_t m;
        s3ext_parse(p, n, &m);
        return m.kind != S3_NONE;
    }
    mn_msg_t m;
    motonav_parse_text(p, n, &m);
    return m.kind != MN_IGNORE;
}

static void test_caps(void)
{
    CHECK(S3_CAPS & S3_CAP_SPEC);
    CHECK_EQ(S3_CAP_SPEC, 1u << 16);
    CHECK(!(OLD_CAPS & S3_CAP_SPEC));
    const char *msg = "#SV,4,10203040";
    for (int fw = 0; fw < 2; fw++)
        for (int app = 0; app < 2; app++) {
            ride_state_t s = {0};
            unsigned caps = fw ? S3_CAPS : OLD_CAPS;
            bool sent = app_sends(app, caps);
            bool took = sent && fw_takes(fw, msg, &s, 1000);
            CHECK_EQ(sent, fw && app);                         // 只有新对新才发
            CHECK_EQ(took, fw && app);
            CHECK_EQ(music_spec_source(&s, 1100), (fw && app) ? MS_SRC_PHONE : MS_SRC_NONE);
            // 老固件就算收到了（App 判断错了）也只是丢掉：老 s3ext 不认 #SV，原版解析器也不认
            ride_state_t s2 = {0};
            CHECK(!fw_takes(false, msg, &s2, 1000));
            CHECK_EQ(s2.spec_src, 0);
        }
}

// ---- 来源：手机 > 麦克风 > 平线 ----
static void test_source(void)
{
    ride_state_t s = {0};
    uint8_t ph[MS_BANDS], mic[MS_BANDS];
    memset(ph, 200, sizeof ph);
    memset(mic, 50, sizeof mic);
    CHECK_EQ(music_spec_source(&s, 0), MS_SRC_NONE);
    CHECK(music_spec_apply(&s, MS_SRC_MIC, mic, MS_BANDS, 1000));
    CHECK_EQ(music_spec_source(&s, 1100), MS_SRC_MIC);
    CHECK(music_spec_apply(&s, MS_SRC_PHONE, ph, MS_BANDS, 1200));   // 手机来了马上接管
    CHECK_EQ(music_spec_source(&s, 1250), MS_SRC_PHONE);
    CHECK(music_spec_phone_fresh(&s, 1650));
    CHECK(!music_spec_apply(&s, MS_SRC_MIC, mic, MS_BANDS, 1650));  // 手机还新，麦克风那帧不收
    CHECK_EQ(s.spec[0], 200);
    CHECK(!music_spec_phone_fresh(&s, 1700));
    CHECK_EQ(music_spec_source(&s, 1700), MS_SRC_NONE);              // 手机断了 0.5 秒
    CHECK(music_spec_apply(&s, MS_SRC_MIC, mic, MS_BANDS, 1750));    // 麦克风接上
    CHECK_EQ(music_spec_source(&s, 1800), MS_SRC_MIC);
    CHECK(!music_spec_apply(&s, 3, mic, MS_BANDS, 1800));
    CHECK(!music_spec_apply(&s, MS_SRC_MIC, mic, 0, 1800));
}

// ---- 显示：切换来源平滑、断了 0.5 秒后平滑落回平线 ----
static void test_view(void)
{
    ride_state_t s = {0};
    ms_view_t v;
    ms_view_reset(&v);
    CHECK(ms_view_never(&s));
    CHECK(!ms_view_step(&v, &s, 100));           // 没数据：平线、不动
    CHECK_NEAR(ms_view_at(&v, 0.5f), 0, 1e-6);

    uint8_t ph[MS_BANDS];
    memset(ph, 255, sizeof ph);
    music_spec_apply(&s, MS_SRC_PHONE, ph, MS_BANDS, 1000);
    CHECK(!ms_view_never(&s));
    ms_view_reset(&v);
    CHECK(ms_view_step(&v, &s, 1000));            // 刚建表盘：直接跳到目标
    CHECK_NEAR(ms_view_at(&v, 0.3f), 1, 1e-6);
    // 手机停了：0.5 秒内保持，之后每 100 ms 往下落，不一下掉到 0
    float prev = 1;
    for (int64_t t = 1100; t < 1500; t += 100) {
        CHECK(ms_view_step(&v, &s, t));
        CHECK_NEAR(ms_view_at(&v, 0.5f), 1, 1e-6);
    }
    int steps = 0;
    bool moving = true;
    for (int64_t t = 1500; moving && t <= 3000; t += 100) {
        moving = ms_view_step(&v, &s, t);
        float now = ms_view_at(&v, 0.5f);
        CHECK(now <= prev);
        if (t == 1500) CHECK(now > 0.3f && now < 0.8f);   // 第一步落一部分，不是直接到底
        prev = now;
        steps++;
    }
    CHECK(!moving);                                // 停下来了：表盘不用再刷
    CHECK_NEAR(ms_view_at(&v, 0.5f), 0, 1e-6);
    CHECK(steps >= 4 && steps <= 12);              // 0.4–1.2 秒落完
    // 手机 → 麦克风：手机 5000 停，麦克风 5600 起（开麦要一点时间），表盘每 50 ms 刷一次，每步都不跳
    ms_view_reset(&v);
    uint8_t mic[MS_BANDS];
    memset(mic, 51, sizeof mic);
    float last = -1, jump = 0, x;
    for (int64_t t = 4000; t < 6500; t += 50) {
        if (t <= 5000) music_spec_apply(&s, MS_SRC_PHONE, ph, MS_BANDS, t);
        if (t >= 5600) CHECK(music_spec_apply(&s, MS_SRC_MIC, mic, MS_BANDS, t));
        ms_view_step(&v, &s, t);
        x = ms_view_at(&v, 0.5f);
        if (last >= 0 && fabsf(x - last) > jump) jump = fabsf(x - last);
        last = x;
    }
    CHECK(jump < 0.3f);
    CHECK_NEAR(ms_view_at(&v, 0.5f), 0.2, 0.01);
    // 麦克风 → 手机：往上也是平滑的（上升 50 ms），一帧走不完
    memset(ph, 255, sizeof ph);
    music_spec_apply(&s, MS_SRC_PHONE, ph, MS_BANDS, 6500);
    ms_view_step(&v, &s, 6520);
    x = ms_view_at(&v, 0.5f);
    CHECK(x > 0.3f && x < 0.9f);
    // 插值：两头就是第一段、最后一段，夹在 0..1
    ride_state_t r = {0};
    uint8_t ramp[4] = {0, 85, 170, 255};
    music_spec_apply(&r, MS_SRC_PHONE, ramp, 4, 100);
    ms_view_reset(&v);
    ms_view_step(&v, &r, 100);
    CHECK_NEAR(ms_view_at(&v, 0), 0, 1e-6);
    CHECK_NEAR(ms_view_at(&v, 1), 1, 1e-6);
    CHECK_NEAR(ms_view_at(&v, 0.5f), 0.5, 0.02);
    CHECK_NEAR(ms_view_at(&v, -1), 0, 1e-6);
}

int main(void)
{
    RUN(test_bands);
    RUN(test_agc);
    RUN(test_codec);
    RUN(test_caps);
    RUN(test_source);
    RUN(test_view);
    return DONE();
}
