/* Copied unchanged from OpenRide (github.com/PathGao/openride, commit 2812376, firmware/host_test/test_coach.c), Apache-2.0.
 * 主机上跑：见 README「电脑上跑算法测试」。 */
#include "check.h"
#include "coach.h"

static const coach_params_t P = { .version = COACH_PARAMS_VERSION, .cp_w = 250, .wprime_j = 20000, .ftp_w = 250 };

static void params_versioned(void)
{
    coach_params_t p = P;
    CHECK(coach_params_valid(&p));
    p.version = COACH_PARAMS_VERSION + 1;
    CHECK(!coach_params_valid(&p));
    p = P;
    p.cp_w = 0;
    CHECK(!coach_params_valid(&p));
}

static void wbal_spend_and_recover(void)
{
    coach_wbal_t w;
    coach_wbal_init(&w, &P);
    for (int i = 0; i < 60; i++) coach_wbal_step(&w, 350);   /* 100 W over CP for 60 s */
    CHECK_NEAR(w.bal_j, 20000 - 6000, 1e-6);
    coach_wbal_step(&w, 150);                                 /* 100 W under CP: recover 100 * 6000/20000 */
    CHECK_NEAR(w.bal_j, 14000 + 30, 1e-6);
    for (int i = 0; i < 3600; i++) coach_wbal_step(&w, 0);
    CHECK(w.bal_j < 20000 && w.bal_j > 19999);                /* approaches W' but never exceeds it */
    for (int i = 0; i < 300; i++) coach_wbal_step(&w, 400);
    CHECK(w.bal_j < 0);                                       /* can go negative: model limit, not a clamp */
}

static void np_constant_and_short(void)
{
    coach_np_t np;
    coach_np_init(&np);
    for (int i = 0; i < 29; i++) coach_np_add(&np, 200);
    CHECK_NEAR(coach_np_get(&np), 0, 0);                      /* under 30 s: none */
    for (int i = 0; i < 600; i++) coach_np_add(&np, 200);
    CHECK_NEAR(coach_np_get(&np), 200, 1e-9);
}

static void np_alternating_above_average(void)
{
    coach_np_t np;
    coach_np_init(&np);
    for (int i = 0; i < 3600; i++) coach_np_add(&np, (i / 60) % 2 ? 300 : 100);   /* 1 min on, 1 min off */
    double v = coach_np_get(&np);
    CHECK(v > 200 && v < 300);
    /* reference: rolling 30 s means computed directly */
    double s4 = 0;
    int n = 0;
    for (int end = 29; end < 3600; end++) {
        double m = 0;
        for (int k = end - 29; k <= end; k++) m += (k / 60) % 2 ? 300 : 100;
        m /= 30;
        s4 += m * m * m * m;
        n++;
    }
    CHECK_NEAR(v, pow(s4 / n, 0.25), 1e-6);
}

static void if_and_tss(void)
{
    CHECK_NEAR(coach_if(250, 250), 1.0, 1e-12);
    CHECK_NEAR(coach_tss(250, 250, 3600), 100.0, 1e-9);      /* one hour at FTP = 100 */
    CHECK_NEAR(coach_tss(200, 250, 7200), 2 * 0.64 * 100, 1e-9);
    CHECK_NEAR(coach_tss(200, 0, 7200), 0, 0);
}

int main(void)
{
    RUN(params_versioned);
    RUN(wbal_spend_and_recover);
    RUN(np_constant_and_short);
    RUN(np_alternating_above_average);
    RUN(if_and_tss);
    return DONE();
}
