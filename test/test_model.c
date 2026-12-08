/* Copied unchanged from OpenRide (github.com/PathGao/openride, commit 2812376, firmware/host_test/test_model.c), Apache-2.0.
 * 主机上跑：见 README「电脑上跑算法测试」。 */
/* Ride model: W'bal recovery constant, zones, grade target, shift advice and its debounce and silences. */
#include <math.h>
#include <string.h>
#include "check.h"
#include "model.h"

static model_params_t params(void)
{
    model_params_t p = { .coach = { COACH_PARAMS_VERSION, 0, 250, 20000, 250 }, .base_w = 200,
                         .chainrings = { 34, 50 }, .n_front = 2,
                         .cogs = { 28, 25, 23, 21, 19, 17, 15, 14, 13, 12, 11 }, .n_rear = 11, .wheel_m = 2.1f, .habit_rpm = 90 };
    return p;
}

/* Speed for a gear and cadence. */
static float speed(const model_params_t *p, int f, int r, float rpm) { return rpm / 60 * p->wheel_m * p->chainrings[f - 1] / p->cogs[r - 1]; }

static model_in_t ride(const model_params_t *p, int f, int r, float rpm, float w)
{
    return (model_in_t){ .has_power = true, .has_cadence = true, .has_speed = true, .power_w = w, .cadence_rpm = rpm,
                         .speed_mps = speed(p, f, r, rpm), .grade_pct = 0, .grade_ahead_pct = NAN };
}

static void wbal_tau(void)
{
    model_params_t p = params();
    model_t a, b; model_out_t o;
    model_init(&a, &p);
    p.tau_scale = 2;
    model_init(&b, &p);
    model_in_t hard = ride(&p, 2, 6, 90, 350), easy = ride(&p, 2, 6, 90, 150);
    for (int i = 0; i < 60; i++) { model_step(&a, &hard, &o); model_step(&b, &hard, &o); }
    CHECK_NEAR(o.wbal_j, 20000 - 60 * 100, 1e-3);
    model_step(&a, &easy, &o);
    float ra = o.wbal_j - 14000;
    model_step(&b, &easy, &o);
    float rb = o.wbal_j - 14000;
    CHECK_NEAR(ra, 100 * 6000 / 20000.0, 1e-3);           /* (CP - P) * (W' - W) / W' */
    CHECK_NEAR(rb, ra / 2, 1e-3);                          /* twice the time constant: half the rate */
    model_in_t none = easy; none.has_power = false;
    model_step(&a, &none, &o);
    CHECK(isnan(o.wbal_j) && o.zone == 0);
}

static void zones_and_target(void)
{
    model_params_t p = params();
    model_t m; model_out_t o;
    model_init(&m, &p);
    model_in_t in = ride(&p, 2, 6, 90, 200);
    for (int i = 0; i < 3; i++) model_step(&m, &in, &o);
    CHECK_EQ(o.zone, 3);                                   /* 200 / 250 = 0.80 */
    in.power_w = 400;
    model_step(&m, &in, &o);
    CHECK_EQ(o.zone, 5);                                   /* 3 s mean (200 + 200 + 400) / 3 = 267 W = 1.07 FTP */
    CHECK_NEAR(o.target_lo_w, 200 * 0.95, 1e-3);
    in.grade_ahead_pct = 5;
    model_step(&m, &in, &o);
    CHECK_NEAR(o.target_hi_w, 220 * 1.05, 1e-3);           /* +10 % at +5 % */
    in.grade_ahead_pct = 20;
    model_step(&m, &in, &o);
    CHECK_NEAR(o.target_hi_w, 240 * 1.05, 1e-3);           /* clamped at 1.2 x base */
    in.grade_ahead_pct = -6;
    model_step(&m, &in, &o);
    CHECK(isnan(o.target_lo_w));                            /* descent: no target */
}

static int steps_until(model_t *m, const model_in_t *in, int max, int dir, model_out_t *o)
{
    for (int i = 1; i <= max; i++) { model_step(m, in, o); if (o->dir == dir) return i; }
    return -1;
}

static void shift_advice(void)
{
    model_params_t p = params();
    uint8_t f, r;
    CHECK(model_gear(&p, 50.0f / 17, &f, &r) && f == 2 && r == 6);
    CHECK(!model_gear(&p, 1.0f, &f, &r));

    model_t m; model_out_t o;
    model_init(&m, &p);
    model_in_t grind = ride(&p, 2, 6, 70, 200);           /* 70 rpm in 50x17, habit 90 */
    CHECK_EQ(steps_until(&m, &grind, 10, 2, &o), MODEL_HOLD_S);
    CHECK(o.source == 2 && o.front == 2 && o.rear == 6);
    CHECK_EQ(o.target_cadence_rpm, (uint16_t)(70.0f * (50.0f / 17) / (50.0f / 19) + 0.5f));   /* 78 rpm in 50x19 */
    /* the rider shifts: advice ends, quiet, then 78 rpm is still low: easier again after quiet + hold */
    model_in_t after = ride(&p, 2, 5, 78, 200);
    model_step(&m, &after, &o);
    CHECK_EQ(o.dir, 0);
    CHECK_EQ(steps_until(&m, &after, 20, 2, &o), MODEL_QUIET_S + MODEL_HOLD_S);

    /* cadence wobbling around the band edge does not flicker the advice */
    model_init(&m, &p);
    int shown = 0;
    for (int i = 0; i < 40; i++) {
        model_in_t w = ride(&p, 2, 6, i % 2 ? 78 : 82, 200);
        model_step(&m, &w, &o);
        shown += o.dir != 0;
    }
    CHECK_EQ(shown, 0);                                    /* 82 rpm is in the band: the 4 s hold never completes */

    /* high cadence: harder, unless the next gear would be worse */
    model_init(&m, &p);
    model_in_t spin = ride(&p, 2, 6, 105, 200);
    CHECK_EQ(steps_until(&m, &spin, 10, 1, &o), MODEL_HOLD_S);
    model_init(&m, &p);
    model_in_t top = ride(&p, 2, 11, 105, 200);           /* smallest cog: nowhere to go */
    CHECK_EQ(steps_until(&m, &top, 10, 1, &o), -1);
    /* 79 rpm in 50x28: the only easier gear is 34x28, 116 rpm, further from the habit than now */
    model_init(&m, &p);
    model_in_t big_step = ride(&p, 2, 1, 79, 200);
    CHECK_EQ(steps_until(&m, &big_step, 10, 2, &o), -1);
}

static void silences(void)
{
    model_params_t p = params();
    model_t m; model_out_t o;
    model_in_t base = ride(&p, 2, 6, 70, 200);
    model_in_t sprint = base; sprint.power_w = 600;        /* > 1.5 x FTP */
    model_in_t down = base; down.grade_pct = -5;
    model_in_t stop = base; stop.speed_mps = 1;
    model_in_t coast = base; coast.cadence_rpm = 0;
    const model_in_t *cases[] = { &sprint, &down, &stop, &coast };
    for (int i = 0; i < 4; i++) {
        model_init(&m, &p);
        CHECK_EQ(steps_until(&m, cases[i], 10, 2, &o), -1);
    }
    /* advice on screen ends at once when a descent starts */
    model_init(&m, &p);
    steps_until(&m, &base, 10, 2, &o);
    model_step(&m, &down, &o);
    CHECK_EQ(o.dir, 0);

    /* a climb ahead: easier early even at the habit's cadence */
    model_init(&m, &p);
    model_in_t climb = ride(&p, 2, 6, 88, 200);
    climb.grade_ahead_pct = 6;
    CHECK_EQ(steps_until(&m, &climb, 10, 2, &o), MODEL_HOLD_S);

    /* electronic groupset without teeth: direction only */
    model_params_t bare = p; bare.n_front = bare.n_rear = 0;
    model_init(&m, &bare);
    model_in_t di2 = base; di2.front = 2; di2.rear = 6;
    CHECK_EQ(steps_until(&m, &di2, 10, 2, &o), MODEL_HOLD_S);
    CHECK(o.source == 1 && o.target_cadence_rpm == 0);
    model_init(&m, &bare);
    model_in_t blind = base;
    CHECK_EQ(steps_until(&m, &blind, 10, 2, &o), MODEL_HOLD_S);
    CHECK_EQ(o.source, 0);
}

static void habit(void)
{
    model_params_t p = params();
    model_t m; model_out_t o;
    model_init(&m, &p);
    model_in_t in = ride(&p, 2, 6, 80, 200);
    for (int i = 0; i < 600; i++) model_step(&m, &in, &o);
    CHECK(o.habit_rpm < 87 && o.habit_rpm > 83);           /* 90 -> 80 with a 600 s time constant: about 1 - 1/e */
}

/* Route plan (ui.md §7 难度热力条): two riders, the same 6 % climb. The light one with a high CP rides it at the
 * pacing target; the heavy one with a lower CP needs more than that just to keep 10 km/h, a zone higher. */
static model_params_t rider(float kg, uint16_t cp)
{
    model_params_t p = { .coach = { COACH_PARAMS_VERSION, 0, cp, 20000, cp }, .rider_kg = kg };
    return p;
}

static void plan_riders(void)
{
    model_seg_t climb = { 1000, 6 };
    model_plan_seg_t a, b;
    model_params_t light = rider(60, 280), heavy = rider(95, 200);
    CHECK(model_plan(&light, &climb, 1, 20000, &a) && model_plan(&heavy, &climb, 1, 20000, &b));
    CHECK_EQ(a.level, 3);                                  /* 0.75 CP + 12 % for the grade = 0.84 CP */
    CHECK_EQ(b.level, 4);                                  /* 193 W for 10 km/h at 104 kg = 0.96 CP */
    CHECK(b.ratio > a.ratio);
}

/* Climbs back to back: the second starts on a W' the first spent, so the same grade reads darker, and the
 * segments expected under 25 % W' are marked. */
static void plan_fatigue(void)
{
    model_params_t heavy = rider(95, 200);
    model_seg_t s[7] = { { 200, 8 }, { 200, 8 }, { 200, 8 }, { 200, 0 }, { 200, 8 }, { 200, 8 }, { 200, 8 } };
    model_plan_seg_t o[7];
    model_plan(&heavy, s, 7, 20000, o);
    CHECK(o[4].level > o[0].level);
    CHECK(o[4].wbal_j < o[0].wbal_j && o[4].ratio == o[0].ratio);   /* same power: only the W' differs */
    CHECK(!o[0].low && o[6].low);
}

/* No CP: the grade alone, flat and downhill neutral. */
static void plan_no_cp(void)
{
    model_params_t p = rider(70, 0);
    model_seg_t s[4] = { { 200, 0 }, { 200, 6 }, { 200, -5 }, { 200, 4 } };
    model_plan_seg_t o[4];
    CHECK(!model_plan(&p, s, 4, 0, o));
    CHECK(o[0].level == 1 && o[1].level == 5 && o[2].level == 1 && o[3].level == 4);
    CHECK(isnan(o[1].ratio) && !o[1].low);
}

/* The same input gives the same plan, bit for bit. */
static void plan_deterministic(void)
{
    model_params_t p = rider(80, 240);
    model_seg_t s[16];
    for (int i = 0; i < 16; i++) s[i] = (model_seg_t){ 200, (float)((i * 7) % 13) - 3 };
    model_plan_seg_t a[16], b[16];
    model_plan(&p, s, 16, 15000, a);
    model_plan(&p, s, 16, 15000, b);
    for (int i = 0; i < 16; i++)
        CHECK(a[i].power_w == b[i].power_w && a[i].wbal_j == b[i].wbal_j && a[i].level == b[i].level && a[i].low == b[i].low);
}

int main(void)
{
    RUN(wbal_tau);
    RUN(zones_and_target);
    RUN(shift_advice);
    RUN(silences);
    RUN(habit);
    RUN(plan_riders);
    RUN(plan_fatigue);
    RUN(plan_no_cp);
    RUN(plan_deterministic);
    return DONE();
}
