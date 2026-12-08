/* Copied unchanged from OpenRide (github.com/PathGao/openride, commit 2812376, firmware/core/coach.c), Apache-2.0.
 * S3-Gate 用法见 main/ride_model.c 和 docs/phone-app-design.md 第 5.5 节。 */
#include "coach.h"
#include <math.h>
#include <string.h>

bool coach_params_valid(const coach_params_t *p)
{
    return p && p->version == COACH_PARAMS_VERSION && p->cp_w > 0 && p->wprime_j > 0;
}

void coach_wbal_init(coach_wbal_t *w, const coach_params_t *p)
{
    w->wprime_j = p->wprime_j;
    w->cp_w = p->cp_w;
    w->bal_j = p->wprime_j;
    w->tau_scale = 1;
}

double coach_wbal_step(coach_wbal_t *w, double p)
{
    if (p >= w->cp_w) w->bal_j -= p - w->cp_w;
    else w->bal_j += (w->cp_w - p) * (w->wprime_j - w->bal_j) / (w->wprime_j * w->tau_scale);
    return w->bal_j;
}

void coach_np_init(coach_np_t *np) { memset(np, 0, sizeof *np); }

void coach_np_add(coach_np_t *np, uint16_t p)
{
    unsigned i = np->n % 30;
    np->sum30 += p;
    if (np->n >= 30) np->sum30 -= np->ring[i];
    np->ring[i] = p;
    np->n++;
    if (np->n >= 30) {
        double m = np->sum30 / 30.0;
        np->sum4 += m * m * m * m;
        np->n4++;
    }
}

double coach_np_get(const coach_np_t *np) { return np->n4 ? pow(np->sum4 / np->n4, 0.25) : 0; }

double coach_if(double np_w, uint16_t ftp) { return ftp ? np_w / ftp : 0; }

double coach_tss(double np_w, uint16_t ftp, uint32_t s)
{
    return ftp ? s * np_w * coach_if(np_w, ftp) / (ftp * 3600.0) * 100.0 : 0;
}
