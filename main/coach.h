/* Copied unchanged from OpenRide (github.com/PathGao/openride, commit 2812376, firmware/core/coach.h), Apache-2.0.
 * S3-Gate 用法见 main/ride_model.c 和 docs/phone-app-design.md 第 5.5 节。 */
/* Coach formulas that run on the device every second (ROADMAP item 12 ①, research/ai-coach.md):
 * W'bal (differential form W2), and weighted power / IF / TSS (T2, T3).
 * The user parameters come from the phone with a version and a fit date. */
#ifndef OPENRIDE_COACH_H
#define OPENRIDE_COACH_H
#include <stdbool.h>
#include <stdint.h>

#define COACH_PARAMS_VERSION 1u   /* layout version of coach_params_t; bump on change */

typedef struct {
    uint16_t version;        /* COACH_PARAMS_VERSION the sender used */
    int64_t  fitted_utc_ms;  /* when CP/W' were fitted (0 = entered by hand) */
    uint16_t cp_w;           /* critical power */
    uint32_t wprime_j;       /* W' */
    uint16_t ftp_w;          /* 0 = unknown: IF and TSS are not computed */
} coach_params_t;

/* Rejects params with another version or zero CP/W'. */
bool coach_params_valid(const coach_params_t *p);

/* tau_scale stretches recovery (research/ai-coach.md 2.1: recovery speed differs a lot between riders): the
 * effective time constant is tau_scale * W' / (CP - P). 1 = the W2 formula; coach_wbal_init sets 1. */
typedef struct { double bal_j; double wprime_j, cp_w, tau_scale; } coach_wbal_t;
void   coach_wbal_init(coach_wbal_t *w, const coach_params_t *p);
/* One second at power_w. Above CP: spend; below: recover proportionally to the deficit. May go below 0. */
double coach_wbal_step(coach_wbal_t *w, double power_w);

/* Weighted power: 30 s rolling mean, 4th-power mean, 4th root. Feed only seconds with a power reading. */
typedef struct {
    uint16_t ring[30];
    uint32_t n;              /* samples fed */
    uint32_t sum30;
    double   sum4;           /* sum of rolling-mean^4 */
    uint32_t n4;             /* rolling means accumulated (from the 30th sample) */
} coach_np_t;
void   coach_np_init(coach_np_t *np);
void   coach_np_add(coach_np_t *np, uint16_t power_w);
double coach_np_get(const coach_np_t *np);   /* 0 before 30 samples */

/* IF = NP/FTP; TSS = s * NP * IF / (FTP * 3600) * 100. Return 0 when ftp_w is 0. */
double coach_if(double np_w, uint16_t ftp_w);
double coach_tss(double np_w, uint16_t ftp_w, uint32_t seconds);

#endif
