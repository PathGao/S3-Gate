/* Copied unchanged from OpenRide (github.com/PathGao/openride, commit 2812376, firmware/core/model.c), Apache-2.0.
 * S3-Gate 用法见 main/ride_model.c 和 docs/phone-app-design.md 第 5.5 节。 */
#include "model.h"
#include <math.h>
#include <string.h>

enum { DIR_NONE = 0, DIR_HARDER = 1, DIR_EASIER = 2 };              /* ShiftDirection */
enum { SRC_UNKNOWN = 0, SRC_ELECTRONIC = 1, SRC_ESTIMATED = 2 };    /* GearSource */

void model_init(model_t *m, const model_params_t *p)
{
    memset(m, 0, sizeof *m);
    m->p = *p;
    if (m->p.wheel_m <= 0) m->p.wheel_m = 2.105f;
    m->habit = p->habit_rpm > 0 ? p->habit_rpm : 88;
    m->wbal_on = coach_params_valid(&p->coach);
    if (m->wbal_on) {
        coach_wbal_init(&m->wbal, &p->coach);
        if (p->tau_scale > 0) m->wbal.tau_scale = p->tau_scale;
    }
}

static float ratio_of(const model_params_t *p, uint8_t f, uint8_t r)
{
    if (!f || !r || f > p->n_front || r > p->n_rear || !p->cogs[r - 1]) return NAN;
    return (float)p->chainrings[f - 1] / p->cogs[r - 1];
}

bool model_gear(const model_params_t *p, float ratio, uint8_t *front, uint8_t *rear)
{
    float best = MODEL_RATIO_TOL;
    bool found = false;
    for (uint8_t f = 1; f <= p->n_front; f++)
        for (uint8_t r = 1; r <= p->n_rear; r++) {
            float e = fabsf(ratio / ratio_of(p, f, r) - 1);
            if (e < best) { best = e; *front = f; *rear = r; found = true; }
        }
    return found;
}

/* The gear after a shift in `dir`; false at the end of the range. Rear first, then the chainring. */
static bool next_gear(const model_params_t *p, uint8_t dir, uint8_t f, uint8_t r, uint8_t *nf, uint8_t *nr)
{
    *nf = f; *nr = r;
    if (!p->n_rear) return true;                       /* electronic without teeth: the end is not known */
    if (dir == DIR_EASIER) { if (r > 1) { *nr = r - 1; return true; } if (f > 1) { *nf = f - 1; return true; } }
    else { if (r < p->n_rear) { *nr = r + 1; return true; } if (f < p->n_front) { *nf = f + 1; return true; } }
    return false;
}

uint8_t model_zone(float r)
{
    return r < 0.55f ? 1 : r < 0.75f ? 2 : r < 0.90f ? 3 : r < 1.05f ? 4 : r < 1.20f ? 5 : r < 1.50f ? 6 : 7;
}

uint8_t model_grade_level(float g) { return g < 3 ? 3 : g < 6 ? 4 : g < 9 ? 5 : g < 12 ? 6 : 7; }

/* Target power for grade g from base: the rule of model_step's target, shared with the route plan. NaN: none. */
static float target_w(const model_params_t *p, float base, float g, bool wbal_low)
{
    if (!base || g < MODEL_DESCENT_PCT) return NAN;
    float t = base * (1 + MODEL_GRADE_ALPHA * g / 100);
    t = fminf(fmaxf(t, 0.6f * base), 1.2f * base);
    return wbal_low ? fminf(t, p->coach.cp_w) : t;
}

void model_step(model_t *m, const model_in_t *in, model_out_t *o)
{
    const model_params_t *p = &m->p;
    memset(o, 0, sizeof *o);
    uint16_t ftp = m->wbal_on ? p->coach.ftp_w : 0;

    /* W'bal and 3 s power */
    o->wbal_j = NAN;
    if (in->has_power) {
        m->pw[m->n_pw++ % 3] = in->power_w;
        if (m->wbal_on) o->wbal_j = (float)coach_wbal_step(&m->wbal, in->power_w);
    } else {
        m->n_pw = 0;
    }
    if (in->has_power && ftp) {
        int k = m->n_pw < 3 ? (int)m->n_pw : 3;
        float s = 0;
        for (int i = 0; i < k; i++) s += m->pw[i];
        o->zone = model_zone(s / k / ftp);
    }

    /* target power for the grade ahead */
    o->target_lo_w = o->target_hi_w = NAN;
    float g = !isnan(in->grade_ahead_pct) ? in->grade_ahead_pct : !isnan(in->grade_pct) ? in->grade_pct : 0;
    float t = target_w(p, p->base_w, g, m->wbal_on && m->wbal.bal_j < 0.25 * m->wbal.wprime_j);
    if (!isnan(t)) {
        o->target_lo_w = t * (1 - MODEL_TARGET_BAND);
        o->target_hi_w = t * (1 + MODEL_TARGET_BAND);
    }

    /* gear */
    uint8_t f = 0, r = 0;
    if (in->front && in->rear) { f = in->front; r = in->rear; o->source = SRC_ELECTRONIC; }
    else if (p->n_front && p->n_rear && in->has_speed && in->has_cadence && in->cadence_rpm >= MODEL_MIN_CAD &&
             model_gear(p, in->speed_mps / (in->cadence_rpm / 60 * p->wheel_m), &f, &r)) o->source = SRC_ESTIMATED;
    o->front = f; o->rear = r;
    bool shifted = f && m->last_front && (f != m->last_front || r != m->last_rear);
    if (f) { m->last_front = f; m->last_rear = r; }

    /* what the cadence asks for */
    bool silent = !in->has_cadence || !in->has_speed || in->speed_mps < MODEL_MIN_SPEED || in->cadence_rpm < MODEL_MIN_CAD ||
                  (!isnan(in->grade_pct) && in->grade_pct < MODEL_DESCENT_PCT) ||
                  (ftp && in->has_power && in->power_w > MODEL_SPRINT_FTP * ftp);
    float c = in->cadence_rpm, h = m->habit;
    uint8_t want = DIR_NONE;
    uint16_t tc = 0;
    if (!silent) {
        bool climb = !isnan(in->grade_ahead_pct) && !isnan(in->grade_pct) &&
                     in->grade_ahead_pct - in->grade_pct >= MODEL_CLIMB_AHEAD && c < h + MODEL_CAD_BAND / 2;
        uint8_t d = c < h - MODEL_CAD_BAND || climb ? DIR_EASIER : c > h + MODEL_CAD_BAND ? DIR_HARDER : DIR_NONE;
        uint8_t nf, nr;
        if (d && (!f || next_gear(p, d, f, r, &nf, &nr))) {
            float now_r = f ? ratio_of(p, f, r) : NAN, next_r = f ? ratio_of(p, nf, nr) : NAN;
            float after = now_r / next_r * c;
            if (isnan(after)) want = d;
            else if (climb || fabsf(after - h) < fabsf(c - h)) { want = d; tc = (uint16_t)(after + 0.5f); }
        }
        bool steady = !in->has_power || !ftp || (in->power_w >= 0.5f * ftp && in->power_w <= 1.05f * ftp);
        if (steady && (isnan(in->grade_pct) || fabsf(in->grade_pct) < 6)) m->habit += (c - m->habit) / MODEL_HABIT_S;
    }

    /* debounce */
    m->t++;
    switch (m->st) {
    case MODEL_IDLE:
        if (want) { m->st = MODEL_PENDING; m->want = want; m->t = 1; }
        break;
    case MODEL_PENDING:
        if (shifted) { m->st = MODEL_QUIET; m->t = 0; }
        else if (want != m->want) { m->st = want ? MODEL_PENDING : MODEL_IDLE; m->want = want; m->t = 1; }
        if (m->st == MODEL_PENDING && m->t >= MODEL_HOLD_S) { m->st = MODEL_SHOWING; m->dir = m->want; m->t = 0; }
        break;
    case MODEL_SHOWING:
        if (shifted || silent || (want != m->dir && m->t >= MODEL_SHOW_S)) { m->st = MODEL_QUIET; m->t = 0; m->dir = DIR_NONE; }
        break;
    case MODEL_QUIET:
        if (m->t >= MODEL_QUIET_S) { m->st = MODEL_IDLE; m->t = 0; }
        break;
    }
    if (m->st == MODEL_SHOWING) {
        o->dir = m->dir;
        o->target_cadence_rpm = want == m->dir ? tc : 0;
    }
    o->habit_rpm = m->habit;
}

/* ---- route plan ----
 * Power on a segment (Martin et al. 1998, "Validation of a mathematical model for road cycling power", J Appl
 * Biomech 14:276): P * eff = v * m g (sin a + Crr cos a) + 0.5 rho CdA v^3, no wind. eff 0.976 (chain drivetrain,
 * same paper); rho 1.225 kg/m^3 (ISA sea level); CdA 0.32 m^2 for the hoods and Crr 0.005 for road tyres are the
 * usual textbook values (e.g. Wilson, Bicycling Science). */
#define G 9.81f
#define RHO 1.225f
#define EFF 0.976f

typedef struct { float m, cda, crr; } body_t;

static float watts_at(const body_t *b, float a, float v)
{
    return (v * b->m * G * (sinf(a) + b->crr * cosf(a)) + 0.5f * RHO * b->cda * v * v * v) / EFF;
}

/* Speed for power w on slope angle a: the root of watts_at(v) = w by bisection (watts_at rises past its only
 * positive root). Coasting (w = 0) downhill: terminal speed, braked to MODEL_MAX_DESCENT_KMH. */
static float speed_at(const body_t *b, float a, float w)
{
    float lo = 0.1f, hi = 30;
    for (int i = 0; i < 40; i++) {
        float mid = (lo + hi) / 2;
        if (watts_at(b, a, mid) < w) lo = mid; else hi = mid;
    }
    return fminf((lo + hi) / 2, MODEL_MAX_DESCENT_KMH / 3.6f);
}

bool model_plan(const model_params_t *p, const model_seg_t *seg, int n, double wbal0_j, model_plan_seg_t *out)
{
    bool cp = coach_params_valid(&p->coach);
    body_t b = { (p->rider_kg > 0 ? p->rider_kg : 70) + (p->bike_kg > 0 ? p->bike_kg : 9),
                 p->cda_m2 > 0 ? p->cda_m2 : 0.32f, p->crr > 0 ? p->crr : 0.005f };
    double wp = p->coach.wprime_j, bal = wbal0_j, tau = p->tau_scale > 0 ? p->tau_scale : 1;
    float base = p->base_w ? p->base_w : MODEL_PLAN_BASE * p->coach.cp_w;
    for (int i = 0; i < n; i++) {
        float g = seg[i].grade_pct;
        model_plan_seg_t *o = &out[i];
        if (!cp) {                                     /* no CP: the grade only; flat and downhill neutral */
            *o = (model_plan_seg_t){ NAN, NAN, NAN, g < 1 ? 1 : model_grade_level(g), false };
            continue;
        }
        /* the pacing rule of model_step, then at least the power to keep MODEL_MIN_CLIMB_KMH uphill */
        float a = atanf(g / 100), w = target_w(p, base, g, bal < 0.25 * wp);
        if (isnan(w)) w = 0;                           /* steep descent: coasting */
        if (g > 0) w = fmaxf(w, watts_at(&b, a, MODEL_MIN_CLIMB_KMH / 3.6f));
        float v = speed_at(&b, a, w), t = seg[i].len_m / v;
        /* W'bal over t seconds at constant w: spend above CP; below, the closed form of coach_wbal_step */
        if (w > p->coach.cp_w) bal -= (w - p->coach.cp_w) * t;
        else bal = wp - (wp - bal) * exp(-(p->coach.cp_w - w) * t / (wp * tau));
        float r = w / p->coach.cp_w;
        /* fatigue: the same effort is harder on a spent W' */
        int lvl = model_zone(r) + (bal < 0.5 * wp) + (bal < 0.25 * wp);
        *o = (model_plan_seg_t){ w, r, (float)bal, (uint8_t)(lvl > 7 ? 7 : lvl), bal < 0.25 * wp };
    }
    return cp;
}
