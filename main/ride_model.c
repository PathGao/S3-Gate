#include "ride_model.h"
#include "climb_view.h"
#include "hr.h"
#include "power_est.h"
#include <math.h>
#include <string.h>

void ride_model_params(const s3_cfg_t *c, float habit, model_params_t *p)
{
    memset(p, 0, sizeof *p);
    p->coach.version = COACH_PARAMS_VERSION;
    p->coach.fitted_utc_ms = (int64_t)c->v[S3K_FIT] * 1000;
    p->coach.cp_w = (uint16_t)c->v[S3K_CP];
    p->coach.wprime_j = (uint32_t)c->v[S3K_WP];
    p->coach.ftp_w = (uint16_t)c->v[S3K_FTP];
    int base = c->v[S3K_BASE] ? c->v[S3K_BASE] : (int)lroundf(MODEL_PLAN_BASE * c->v[S3K_CP]);
    p->base_w = (uint16_t)base;
    if (c->dt[0]) s3cfg_parse_dt(c->dt, p->chainrings, &p->n_front, p->cogs, &p->n_rear);
    p->wheel_m = c->v[S3K_WHL] / 1000.0f;
    p->habit_rpm = habit;
    p->rider_kg = c->v[S3K_KG] / 10.0f;
    p->bike_kg = c->v[S3K_BKG] / 10.0f;
    p->cda_m2 = c->v[S3K_CDA] / 1000.0f;
    p->crr = c->v[S3K_CRR] / 10000.0f;
}

bool ride_model_key(int k)
{
    return k == S3K_WHL || k == S3K_FTP || k == S3K_CP || k == S3K_WP || k == S3K_FIT || k == S3K_KG ||
           k == S3K_BKG || k == S3K_CDA || k == S3K_CRR || k == S3K_BASE || k == S3K_DT;
}

void ride_model_reset(ride_model_t *r, const s3_cfg_t *c, float habit)
{
    model_params_t p;
    ride_model_params(c, habit, &p);
    model_init(&r->m, &p);
    r->init = true;
    r->has_prev = false;
}

float ride_model_habit(const ride_model_t *r)
{
    return r->init ? r->m.habit : 0;
}

// 建议方向上的下一档（同 model.c 的 next_gear：先换飞轮，到头再换牙盘）。1 基下标
static bool next_gear(const model_params_t *p, uint8_t dir, uint8_t f, uint8_t r, uint8_t *nf, uint8_t *nr)
{
    *nf = f;
    *nr = r;
    if (dir == 2) {
        if (r > 1) { *nr = r - 1; return true; }
        if (f > 1) { *nf = f - 1; return true; }
    } else {
        if (r < p->n_rear) { *nr = r + 1; return true; }
        if (f < p->n_front) { *nf = f + 1; return true; }
    }
    return false;
}

void ride_model_step(ride_model_t *r, const s3_cfg_t *c, ride_state_t *s, bool bike, int64_t now)
{
    if (!r->init) ride_model_reset(r, c, 0);
    if (!bike) {
        s->model_on = false;
        r->has_prev = false;
        return;
    }
    const model_params_t *p = &r->m.p;
    model_in_t in = {0};
    in.has_speed = s->speed_src != SPD_NONE;
    in.speed_mps = in.has_speed ? s->speed_kmh / 3.6f : 0;
    in.has_cadence = s->csc_connected;
    in.cadence_rpm = s->cadence_rpm;
    in.has_power = s->has_power;
    in.power_w = (float)s->power_w;
    in.grade_pct = climb_view_grade(s, now);
    in.grade_ahead_pct = s->grade_ahead;

    model_out_t o;
    model_step(&r->m, &in, &o);

    // 没有功率计：估算功率，只用来给区间色（W'bal 仍是 NaN）
    float accel = in.has_speed && r->has_prev ? in.speed_mps - r->prev_mps : 0;
    r->has_prev = in.has_speed;
    r->prev_mps = in.speed_mps;
    s->pwr_est = !in.has_power;
    s->power_est_w = NAN;
    if (s->pwr_est && in.has_speed) {
        float m = p->rider_kg + p->bike_kg;
        s->power_est_w = power_est(in.speed_mps, in.grade_pct, accel, m, p->cda_m2, p->crr);
        int ftp = c->v[S3K_FTP] ? c->v[S3K_FTP] : c->v[S3K_CP];
        o.zone = ftp ? model_zone(s->power_est_w / ftp) : 0;
    }

    s->model_on = true;
    s->wp_j = (uint32_t)c->v[S3K_WP];
    s->ftp_w = (uint16_t)(c->v[S3K_FTP] ? c->v[S3K_FTP] : c->v[S3K_CP]);
    s->wbal_j = o.wbal_j;
    s->zone = o.zone;
    s->tgt_lo_w = o.target_lo_w;
    s->tgt_hi_w = o.target_hi_w;
    s->shift_dir = o.dir;
    s->tgt_cad = o.target_cadence_rpm;
    bool gear = o.front && o.rear && o.front <= p->n_front && o.rear <= p->n_rear;
    s->gear_f = gear ? p->chainrings[o.front - 1] : 0;
    s->gear_r = gear ? p->cogs[o.rear - 1] : 0;
    uint8_t nf, nr;
    if (gear && o.dir && next_gear(p, o.dir, o.front, o.rear, &nf, &nr)) {
        s->shift_f = p->chainrings[nf - 1];
        s->shift_r = p->cogs[nr - 1];
    } else {
        s->shift_f = s->shift_r = 0;
    }
}

void ride_zones_tick(const s3_cfg_t *c, ride_state_t *s)
{
    int ftp = c->v[S3K_FTP] ? c->v[S3K_FTP] : c->v[S3K_CP];
    s->hr_zone = s->has_hr ? hr_zone(s->hr_bpm, c->v[S3K_HRM]) : 0;
    s->power_zone = s->has_power && ftp ? model_zone((float)s->power_w / ftp) : 0;
    if (s->speed_src == SPD_NONE || s->speed_kmh <= RIDE_ZONE_MOVING_KMH) return;
    if (s->power_zone) {
        s->zone_s[s->power_zone - 1]++;
        s->zone_hr = false;
    } else if (s->hr_zone) {
        s->zone_s[s->hr_zone - 1]++;
        s->zone_hr = true;
    }
}
