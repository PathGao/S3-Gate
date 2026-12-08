// 主机上跑：cc -I main test/test_ride_model.c main/ride_model.c main/power_est.c main/model.c main/coach.c \
//              main/s3ext.c main/climb_view.c main/hr.c -lm -o /tmp/t && /tmp/t
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "ride_model.h"
#include "power_est.h"

static bool near(double a, double b, double tol) { return fabs(a - b) <= tol; }

static void test_power_est(void)
{
    // 平路 30 km/h、80 kg、CdA 0.32、Crr 0.005：空气 ½·1.225·0.32·8.33³ ≈ 113 W，滚阻 ≈ 33 W，÷0.975 ≈ 150 W
    float v = 30 / 3.6f;
    float flat = power_est(v, 0, 0, 79, 0.32f, 0.005f);
    assert(near(flat, 150, 5));
    assert(near(power_est(v, NAN, 0, 79, 0.32f, 0.005f), flat, 1e-3));   // 坡度不知道当 0
    // 8% 坡 12 km/h：重力 79·9.81·sin(atan .08)·3.33 ≈ 206 W，加滚阻空气 ≈ 230 W
    assert(near(power_est(12 / 3.6f, 8, 0, 79, 0.32f, 0.005f), 230, 10));
    // 加速多出 m·a·v
    assert(near(power_est(v, 0, 0.5f, 79, 0.32f, 0.005f) - flat, 79 * 0.5 * v / 0.975, 1));
    // 下坡、停车：不出负数
    assert(power_est(v, -8, 0, 79, 0.32f, 0.005f) == 0);
    assert(power_est(0, 5, 0, 79, 0.32f, 0.005f) == 0);
}

static ride_state_t riding(float kmh, float rpm)
{
    ride_state_t s = {0};
    s.speed_src = SPD_CSC;
    s.speed_kmh = kmh;
    s.csc_connected = true;
    s.cadence_rpm = rpm;
    s.grade_ahead = NAN;
    return s;
}

// 50x17、2.105 m 轮周、踏频 rpm 时的车速
static float kmh_at(int ring, int cog, float rpm) { return rpm / 60 * 2.105f * ring / cog * 3.6f; }

static void test_defaults(void)
{
    s3_cfg_t c;
    s3cfg_defaults(&c);
    model_params_t p;
    ride_model_params(&c, 0, &p);
    assert(near(p.wheel_m, 2.105, 1e-6) && near(p.rider_kg, 70, 1e-6) && near(p.bike_kg, 9, 1e-6));
    assert(near(p.cda_m2, 0.32, 1e-6) && near(p.crr, 0.005, 1e-6));
    assert(p.n_front == 0 && p.n_rear == 0 && p.base_w == 0 && !coach_params_valid(&p.coach));
    // 有 CP 没填基准功率：0.75 × CP
    s3cfg_set(&c, S3K_CP, "280");
    s3cfg_set(&c, S3K_WP, "20000");
    ride_model_params(&c, 0, &p);
    assert(p.base_w == 210 && coach_params_valid(&p.coach));
    s3cfg_set(&c, S3K_BASE, "190");
    ride_model_params(&c, 0, &p);
    assert(p.base_w == 190);
}

// 没下发齿比：踏频长时间低于习惯，只给「换轻」方向，不给档位
static void test_no_drivetrain(void)
{
    s3_cfg_t c;
    s3cfg_defaults(&c);
    ride_model_t r = {0};
    ride_model_reset(&r, &c, 0);
    ride_state_t s = riding(20, 70);
    for (int i = 0; i < MODEL_HOLD_S; i++) ride_model_step(&r, &c, &s, true, 1000);
    assert(s.model_on && s.shift_dir == 2);
    assert(s.gear_f == 0 && s.gear_r == 0 && s.shift_f == 0 && s.tgt_cad == 0);
    // 没有功率计：W'bal 无效，功率是估算的
    assert(isnan(s.wbal_j) && s.pwr_est && s.power_est_w > 0);
    // 离开自行车模式
    ride_model_step(&r, &c, &s, false, 1000);
    assert(!s.model_on);
}

// 有齿比：50x17 踏频 70，持续 MODEL_HOLD_S 秒后建议换轻到 50x19，换后踏频按齿比算
static void test_shift_with_gear(void)
{
    s3_cfg_t c;
    s3cfg_defaults(&c);
    assert(s3cfg_set(&c, S3K_DT, "34/50:28/25/23/21/19/17/15/14/13/12/11"));
    ride_model_t r = {0};
    ride_model_reset(&r, &c, 0);
    ride_state_t s = riding(kmh_at(50, 17, 70), 70);
    ride_model_step(&r, &c, &s, true, 1000);
    assert(s.gear_f == 50 && s.gear_r == 17 && s.shift_dir == 0);   // 第 1 秒还在等
    for (int i = 1; i < MODEL_HOLD_S; i++) ride_model_step(&r, &c, &s, true, 1000);
    assert(s.shift_dir == 2 && s.shift_f == 50 && s.shift_r == 19);
    assert(s.tgt_cad == (uint16_t)(70.0f * 19 / 17 + 0.5f));
    // 换了档：建议立刻收起
    s.speed_kmh = kmh_at(50, 19, 78);
    s.cadence_rpm = 78;
    ride_model_step(&r, &c, &s, true, 1000);
    assert(s.shift_dir == 0 && s.gear_r == 19);
}

// 有功率计和 CP/W'：W'bal 照常算，不估算；坡度来自 #CG
static void test_power_meter(void)
{
    s3_cfg_t c;
    s3cfg_defaults(&c);
    s3cfg_set(&c, S3K_CP, "250");
    s3cfg_set(&c, S3K_WP, "20000");
    s3cfg_set(&c, S3K_FTP, "250");
    ride_model_t r = {0};
    ride_model_reset(&r, &c, 0);
    ride_state_t s = riding(25, 90);
    s.has_power = true;
    s.power_w = 350;
    for (int i = 0; i < 10; i++) ride_model_step(&r, &c, &s, true, 1000);
    assert(near(s.wbal_j, 20000 - 10 * 100, 1e-2));
    assert(!s.pwr_est && isnan(s.power_est_w) && s.zone == 6);
    assert(s.wp_j == 20000 && s.ftp_w == 250);
    // 平路目标 = 0.75 × CP（四舍五入 188）± 5%
    assert(near(s.tgt_lo_w, 188.0 * 0.95, 0.5) && near(s.tgt_hi_w, 188.0 * 1.05, 0.5));
    // 5% 坡：目标升 10%
    s.grade_x10 = 50;
    s.grade_q = 2;
    s.grade_ms = 1000;
    ride_model_step(&r, &c, &s, true, 2000);
    assert(near(s.tgt_lo_w, 188.0 * 1.1 * 0.95, 0.5));
    // 坡度过期（> 5 秒）回到平路
    ride_model_step(&r, &c, &s, true, 7000);
    assert(near(s.tgt_lo_w, 188.0 * 0.95, 0.5));
    // 参数改了重建：W'bal 回满
    s3cfg_set(&c, S3K_WP, "18000");
    ride_model_reset(&r, &c, ride_model_habit(&r));
    s.power_w = 250;
    ride_model_step(&r, &c, &s, true, 7000);
    assert(near(s.wbal_j, 18000, 1e-2));
}

// 估算功率给区间：FTP 250，平路 30 km/h 约 150 W → Z2
static void test_est_zone(void)
{
    s3_cfg_t c;
    s3cfg_defaults(&c);
    s3cfg_set(&c, S3K_FTP, "250");
    ride_model_t r = {0};
    ride_model_reset(&r, &c, 0);
    ride_state_t s = riding(30, 90);
    ride_model_step(&r, &c, &s, true, 1000);
    ride_model_step(&r, &c, &s, true, 2000);
    assert(s.pwr_est && near(s.power_est_w, 150, 6) && s.zone == 2 && isnan(s.wbal_j));
    assert(s.wp_j == 0 && s.ftp_w == 250);
    assert(ride_model_key(S3K_DT) && ride_model_key(S3K_WHL) && !ride_model_key(S3K_BR));
}

// 区间累计（zone_s）：有功率计且填了 FTP 时按功率区间，否则按心率区间；停车不累计
static void test_zones(void)
{
    s3_cfg_t c;
    s3cfg_defaults(&c);
    ride_state_t s = {0};
    s.speed_src = SPD_CSC;
    s.speed_kmh = 25;
    s.has_hr = true;
    s.hr_bpm = 150;
    ride_zones_tick(&c, &s);                        // 没填最大心率、FTP：不算区间
    assert(s.hr_zone == 0 && s.power_zone == 0);
    for (int i = 0; i < 7; i++) assert(s.zone_s[i] == 0);

    assert(s3cfg_set(&c, S3K_HRM, "190"));
    for (int i = 0; i < 3; i++) ride_zones_tick(&c, &s);
    assert(s.hr_zone == 3 && s.zone_s[2] == 3 && s.zone_hr);   // 150 / 190 = 79 %：Z3

    s.has_power = true;                              // 功率计连着但没 FTP：还按心率
    s.power_w = 250;
    ride_zones_tick(&c, &s);
    assert(s.power_zone == 0 && s.zone_s[2] == 4);

    assert(s3cfg_set(&c, S3K_FTP, "250"));           // 250 / 250 = 100 %：Z4
    ride_zones_tick(&c, &s);
    assert(s.power_zone == 4 && s.zone_s[3] == 1 && !s.zone_hr && s.zone_s[2] == 4);

    assert(s3cfg_set(&c, S3K_FTP, "0") && s3cfg_set(&c, S3K_CP, "200"));   // 没 FTP 用 CP：125 % Z6
    ride_zones_tick(&c, &s);
    assert(s.power_zone == 6 && s.zone_s[5] == 1);

    s.speed_kmh = 0.5f;                              // 停着：区间照算，不累计
    ride_zones_tick(&c, &s);
    assert(s.power_zone == 6 && s.zone_s[5] == 1);
    s.speed_kmh = 20;
    s.speed_src = SPD_NONE;                          // 没有车速来源也不累计
    ride_zones_tick(&c, &s);
    assert(s.zone_s[5] == 1);

    s.has_power = s.has_hr = false;                  // 都断了：区间清零
    ride_zones_tick(&c, &s);
    assert(s.hr_zone == 0 && s.power_zone == 0);
}

int main(void)
{
    test_power_est();
    test_defaults();
    test_no_drivetrain();
    test_shift_with_gear();
    test_power_meter();
    test_est_zone();
    test_zones();
    puts("test_ride_model ok");
    return 0;
}
