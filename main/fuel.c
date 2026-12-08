#include "fuel.h"
#include <math.h>
#include <string.h>

void fuel_reset(fuel_t *f) { memset(f, 0, sizeof *f); }

void fuel_tick(fuel_t *f, float dt_s, bool has_pct, int pct, bool has_maf, float maf_gps, bool has_kmh, float kmh,
               bool diesel)
{
    if (!has_pct) {
        f->pct_ok = false;
    } else if (!f->pct_ok || fabsf(pct - f->pct) >= FUEL_PCT_JUMP) {
        f->pct = (float)pct;   // 第一次、或加满油后的跳变：直接跟过去
        f->pct_ok = true;
    } else {
        f->pct += (pct - f->pct) * dt_s / (FUEL_PCT_TAU_S + dt_s);
    }
    if (!has_maf || !has_kmh || dt_s <= 0 || dt_s > 5) return;   // 断了一阵：这段不算
    // 汽油空燃比 14.7、密度 740 g/L；柴油 14.5、832 g/L
    float afr = diesel ? 14.5f : 14.7f, gpl = diesel ? 832.0f : 740.0f;
    f->sum_l += maf_gps / afr / gpl * dt_s;
    f->sum_km += kmh * dt_s / 3600.0f;
    f->unsaved_km += kmh * dt_s / 3600.0f;
    if (f->sum_km > FUEL_WIN_KM) {   // 两边等比缩回 50 km：比值不变，旧数据权重慢慢变小
        float k = FUEL_WIN_KM / f->sum_km;
        f->sum_l *= k;
        f->sum_km = FUEL_WIN_KM;
    }
}

float fuel_avg_l100(const fuel_t *f, int def_x10)
{
    if (f->sum_km >= FUEL_MIN_KM && f->sum_l > 0) return f->sum_l / f->sum_km * 100.0f;
    return def_x10 > 0 ? def_x10 / 10.0f : FUEL_DEF_L100;
}

int fuel_range_km(const fuel_t *f, int tank_l, int def_x10, bool ev)
{
    if (ev || tank_l <= 0 || !f->pct_ok) return -1;
    float l100 = fuel_avg_l100(f, def_x10);
    if (l100 < 1.0f) l100 = 1.0f;   // 下坡滑行攒出来的离谱小值
    return (int)lroundf(f->pct / 100.0f * tank_l / l100 * 100.0f);
}
