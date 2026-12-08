#pragma once
// 没有功率计时估算骑行功率（docs/phone-app-design.md 第 5.5.3 节，OpenRide research/ai-coach.md 2.3 的功率方程）。
// 纯 C，主机上测：test/test_ride_model.c。
// P = v·(m·g·Crr + m·g·坡度 + ½·ρ·CdA·v²) + m·a·v，再除以传动效率 0.975；无风。
// 只用于目标功率带和区间色（界面标「估」），不进 W'bal。
#define POWER_EST_RHO 1.225f
#define POWER_EST_EFF 0.975f

// v 米/秒，grade_pct 坡度 %（NaN 当 0），accel 米/秒²，mass_kg 人加车。结果夹到 ≥ 0
float power_est(float v, float grade_pct, float accel, float mass_kg, float cda, float crr);
