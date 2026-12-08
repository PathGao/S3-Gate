#pragma once
// 平均油耗和续航（docs/operation-logic.md 11.9）。纯 C，主机上测：test/test_obd.c。
// obd.c 每秒调一次 fuel_tick，再用 fuel_range_km 算续航。
//
//   续航 km = 油量% / 100 × 油箱 L ÷ 平均油耗 L/100km × 100
//   平均油耗：车有 MAF（PID 0x10）就实测：燃油 g/s = 进气 g/s ÷ 空燃比，L = g ÷ 密度；
//            按最近约 50 km 的油和里程求比值（超过 50 km 两边等比缩回 50 km，旧数据慢慢淡出）。
//            实测不到 2 km 或没有 MAF：用设置键 l100，没填按 8.0。
#include <stdbool.h>
#include <stdint.h>

#define FUEL_WIN_KM 50.0f
#define FUEL_MIN_KM 2.0f          // 实测里程少于这个不用实测值
#define FUEL_DEF_L100 8.0f
#define FUEL_PCT_TAU_S 30.0f      // 油量平滑：浮子随刹车、转弯晃
#define FUEL_PCT_JUMP 8.0f        // 和平滑值差这么多个百分点（加油、换算出错恢复）直接跟过去
#define FUEL_SAVE_KM 1.0f         // 每实测 1 km 存一次 NVS

typedef struct {
    float sum_l, sum_km;          // 窗口里的油（L）和里程（km），存 NVS
    float unsaved_km;             // 上次存盘后又实测了多少 km
    bool pct_ok;
    float pct;                    // 平滑后的油量 %
} fuel_t;

void fuel_reset(fuel_t *f);
// 每秒一次。has_maf / has_kmh 为假时不累计油耗；has_pct 为假时油量作废（下次读到直接跟过去）
void fuel_tick(fuel_t *f, float dt_s, bool has_pct, int pct, bool has_maf, float maf_gps, bool has_kmh, float kmh,
               bool diesel);
// 当前平均油耗 L/100km。def_x10 = 设置键 l100（x10），0 = 没填
float fuel_avg_l100(const fuel_t *f, int def_x10);
// 续航 km，算不了返回 -1：油箱没填（tank_l = 0）、没有油量、电车
int fuel_range_km(const fuel_t *f, int tank_l, int def_x10, bool ev);
// 实测了 1 km 以上没存：该存 NVS 了（调用方存完调 fuel_saved）
static inline bool fuel_want_save(const fuel_t *f) { return f->unsaved_km >= FUEL_SAVE_KM; }
static inline void fuel_saved(fuel_t *f) { f->unsaved_km = 0; }
