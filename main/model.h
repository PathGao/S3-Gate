/* Copied unchanged from OpenRide (github.com/PathGao/openride, commit 2812376, firmware/core/model.h), Apache-2.0.
 * S3-Gate 用法见 main/ride_model.c 和 docs/phone-app-design.md 第 5.5 节。 */
/* Ride model, run on the device once a second (FIRMWARE §3.2 thread `model`, PROTOCOL §13.15). Deterministic
 * formulas, not AI. It is also the reference for the device-side official plugin: the plugin gets the same
 * model_in_t and returns a model_out_t.
 *
 *  - W'bal: coach.c, differential form with an adjustable recovery time constant.
 *  - Power zone: Coggan's 7 zones of FTP on 3 s power.
 *  - Target power range for the grade ahead (research/ai-coach.md 3, the version without a route plan):
 *    target = base * (1 + MODEL_GRADE_ALPHA * grade_ahead), clamped to [0.6, 1.2] * base, and to CP while
 *    W'bal is under 25 %. MODEL_TARGET_BAND either side. Descents steeper than MODEL_DESCENT_PCT: no target.
 *  - Shift advice: cadence against the rider's habit (an average of their steady cadence, learnt slowly), the gear
 *    from an electronic groupset or estimated from speed / cadence and Settings.drivetrain. Silent when stopped,
 *    coasting, descending or sprinting. Advice is given only when the next gear brings the cadence closer to the
 *    habit, so it cannot bounce between two gears.
 *  - Route plan (model_plan): power, zone and W'bal for each ~200 m of the route ahead, for the difficulty bar on the
 *    left of the screen (ui.md §7, FIRMWARE §3.2 骑行模型). Proposal, waiting for the user.
 * All thresholds are proposals. */
#ifndef OPENRIDE_MODEL_H
#define OPENRIDE_MODEL_H
#include <stdbool.h>
#include <stdint.h>
#include "coach.h"

#define MODEL_MAX_FRONT 3
#define MODEL_MAX_REAR 13
#define MODEL_GRADE_ALPHA 2.0f         /* +10 % power at +5 % grade */
#define MODEL_TARGET_BAND 0.05f
#define MODEL_DESCENT_PCT (-3.0f)
#define MODEL_CAD_BAND 10.0f           /* rpm either side of the habit before advising */
#define MODEL_HOLD_S 4                 /* the condition must hold this long */
#define MODEL_SHOW_S 3                 /* advice stays at least this long */
#define MODEL_QUIET_S 3                /* after a shift or the end of advice */
#define MODEL_RATIO_TOL 0.06f          /* measured ratio within 6 % of a gear: that gear */
#define MODEL_HABIT_S 600.0f           /* time constant of the cadence habit */
#define MODEL_MIN_SPEED 2.0f           /* m/s: slower is stopped */
#define MODEL_MIN_CAD 30.0f            /* rpm: less is coasting */
#define MODEL_SPRINT_FTP 1.5f          /* power above 1.5 x FTP is a sprint */
#define MODEL_CLIMB_AHEAD 4.0f         /* grade ahead this much steeper than now: shift easier early */
#define MODEL_SEG_M 200.0f             /* route plan: one segment */
#define MODEL_PLAN_BASE 0.75f          /* route plan without base_w: ride at this share of CP */
#define MODEL_MIN_CLIMB_KMH 10.0f      /* route plan: slower than this on a climb the rider pushes harder or walks */
#define MODEL_MAX_DESCENT_KMH 50.0f    /* route plan: brakes above this when coasting */

typedef struct {
    coach_params_t coach;              /* CP, W', FTP; invalid: no W'bal, no zones */
    double tau_scale;                  /* 0 = 1 */
    uint16_t base_w;                   /* steady target power, 0 = no target */
    uint8_t chainrings[MODEL_MAX_FRONT], n_front;   /* small to large (Settings.drivetrain) */
    uint8_t cogs[MODEL_MAX_REAR], n_rear;           /* large to small: rear gear 1 = the largest cog */
    float wheel_m;
    float habit_rpm;                   /* the stored habit; 0 = start from 88 */
    /* route plan; 0 = the default. Settings has only the rider's weight (user_weight_g), the rest are defaults */
    float rider_kg, bike_kg;           /* 70, 9 */
    float cda_m2, crr;                 /* 0.32 (hoods), 0.005 */
} model_params_t;

typedef struct {                       /* one second */
    bool has_power, has_cadence, has_speed;
    float power_w, cadence_rpm, speed_mps;
    float grade_pct, grade_ahead_pct;  /* NaN: unknown */
    uint8_t front, rear;               /* electronic groupset, 0 = none */
} model_in_t;

typedef enum { MODEL_IDLE, MODEL_PENDING, MODEL_SHOWING, MODEL_QUIET } model_shift_state_t;

typedef struct {
    float wbal_j;                      /* NaN: no params or no power */
    uint8_t zone;                      /* 1..7, 0 = none */
    float target_lo_w, target_hi_w;    /* NaN: no target */
    uint8_t dir;                       /* ShiftDirection */
    uint8_t source;                    /* GearSource */
    uint8_t front, rear;               /* 1-based, 0 = unknown */
    uint16_t target_cadence_rpm;       /* after the advised shift, 0 = unknown */
    float habit_rpm;                   /* to be stored by the owner */
} model_out_t;

typedef struct {
    model_params_t p;
    bool wbal_on;
    coach_wbal_t wbal;
    float pw[3]; uint32_t n_pw;        /* 3 s power */
    float habit;
    model_shift_state_t st;
    uint8_t dir, want;                 /* shown / pending direction */
    uint32_t t;                        /* seconds in the current state */
    uint8_t last_front, last_rear;     /* to see a shift */
} model_t;

/* One route segment ahead, and what the plan expects there. */
typedef struct { float len_m, grade_pct; } model_seg_t;
typedef struct {
    float power_w, ratio;              /* expected power and its share of CP; NaN without CP */
    float wbal_j;                      /* W'bal at the end of the segment; NaN without CP */
    uint8_t level;                     /* 1..7 state colour (ui_zone_rgb): zone plus fatigue, or the grade level */
    bool low;                          /* W'bal expected under 25 % of W' */
} model_plan_seg_t;

/* Plan n segments from W'bal wbal0_j (W' when starting fresh). Pure and deterministic. Without valid CP/W' the
 * levels come from the grade alone and the function returns false. */
bool model_plan(const model_params_t *p, const model_seg_t *seg, int n, double wbal0_j, model_plan_seg_t *out);
/* Coggan zone 1..7 for power as a share of FTP (or CP). */
uint8_t model_zone(float ratio);
/* Grade state level 3..7 (visual.md: <3 % green, 3~6 yellow, 6~9 red, 9~12 magenta, >=12 purple). */
uint8_t model_grade_level(float grade_pct);

void model_init(model_t *m, const model_params_t *p);
void model_step(model_t *m, const model_in_t *in, model_out_t *out);
/* The gear for a measured chainring/cog ratio; false when no gear is within MODEL_RATIO_TOL. */
bool model_gear(const model_params_t *p, float ratio, uint8_t *front, uint8_t *rear);

#endif
