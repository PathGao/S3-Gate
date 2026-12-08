#pragma once
// 骑行模型在仪表上的接线（docs/phone-app-design.md 第 5.5 节）：从 ride_state 和设置键拼 model.c 的输入，
// 每秒 model_step 一次，结果写回 ride_state。纯 C，主机上测：test/test_ride_model.c。
#include <stdbool.h>
#include "model.h"
#include "ride_state.h"
#include "s3ext.h"

#define RIDE_MODEL_HABIT_DEF 88.0f

typedef struct {
    model_t m;
    bool init;
    bool has_prev;
    float prev_mps;      // 上一秒车速，算加速度
} ride_model_t;

// 设置键 → 模型参数。habit 是存下的踏频习惯（0 = 从 88 开始）。
// 没下发的用默认：轮周长 2105 mm、体重 70 kg、车重 9 kg、CdA 0.32、Crr 0.005、基准功率 0.75 × CP。
// 没下发齿比时不推算档位，只给方向（踏频偏离习惯）；没有 CP/W' 时不算 W'bal。
void ride_model_params(const s3_cfg_t *c, float habit, model_params_t *p);
// 这个设置键（s3_key_t）是不是模型参数：#SK 改了它要 ride_model_reset（s3link.c 和 preview --replay 共用）
bool ride_model_key(int k);
// 参数变了（#SK）时重建：W'bal 从满值重新开始，踏频习惯接着用
void ride_model_reset(ride_model_t *r, const s3_cfg_t *c, float habit);
// 一秒。bike 为假（不在自行车模式）时只把 model_on 清掉。now_ms 判坡度过期用。
void ride_model_step(ride_model_t *r, const s3_cfg_t *c, ride_state_t *s, bool bike, int64_t now_ms);
// 现在学到的踏频习惯（存 NVS 用）
float ride_model_habit(const ride_model_t *r);

// 区间（第 6.6 节 zone_s）：每秒在锁里调一次。按设置键 hrm（最大心率）算 hr_zone（hr.c 1..5），
// 按 ftp（没填用 cp）算 power_zone（model_zone 1..7）；车速 > 1 km/h 的秒给 zone_s 加 1：
// 有功率计且有 FTP 时记功率区间，否则有心率且有最大心率时记心率区间
#define RIDE_ZONE_MOVING_KMH 1.0f
void ride_zones_tick(const s3_cfg_t *c, ride_state_t *s);
