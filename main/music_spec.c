#include "music_spec.h"
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#include "esp_log.h"
#endif

// ---------------- 协议 #SV ----------------

static size_t skip_ws(const uint8_t *p, size_t n)
{
    size_t i = 0;
    while (i < n && (p[i] == ' ' || p[i] == '\t' || p[i] == '\r' || p[i] == '\n')) i++;
    return i;
}

bool music_spec_is_msg(const uint8_t *p, size_t n)
{
    size_t i = skip_ws(p, n);
    return n - i >= 4 && memcmp(p + i, "#SV,", 4) == 0;
}

static int hexv(uint8_t c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

int music_spec_parse(const uint8_t *p, size_t n, uint8_t out[MS_MAX])
{
    size_t i = skip_ws(p, n);
    while (n > i && (p[n - 1] == ' ' || p[n - 1] == '\r' || p[n - 1] == '\n' || p[n - 1] == '\t' || p[n - 1] == 0)) n--;
    if (n - i < 4 || memcmp(p + i, "#SV,", 4) != 0) return -1;
    i += 4;
    int cnt = 0, digits = 0;
    while (i < n && p[i] >= '0' && p[i] <= '9' && digits < 3) cnt = cnt * 10 + (p[i++] - '0'), digits++;
    if (!digits || i >= n || p[i] != ',' || cnt < 1 || cnt > MS_MAX) return -1;
    i++;
    if (n - i != (size_t)cnt * 2) return -1;
    uint8_t tmp[MS_MAX];
    for (int k = 0; k < cnt; k++) {
        int h = hexv(p[i + 2 * k]), l = hexv(p[i + 2 * k + 1]);
        if (h < 0 || l < 0) return -1;
        tmp[k] = (uint8_t)(h << 4 | l);
    }
    memcpy(out, tmp, cnt);
    return cnt;
}

int music_spec_fmt(char *buf, size_t size, const uint8_t *v, int n)
{
    if (n < 1 || n > MS_MAX) return -1;
    int len = snprintf(buf, size, "#SV,%d,", n);
    if (len < 0 || (size_t)len + 2 * n + 1 > size) return -1;
    static const char hx[] = "0123456789ABCDEF";
    for (int k = 0; k < n; k++) {
        buf[len++] = hx[v[k] >> 4];
        buf[len++] = hx[v[k] & 15];
    }
    buf[len] = 0;
    return len;
}

// ---------------- 存、选来源 ----------------

bool music_spec_phone_fresh(const ride_state_t *s, int64_t now)
{
    return s->spec_src == MS_SRC_PHONE && now - s->spec_ms < MS_FRESH_MS;
}

bool music_spec_apply(ride_state_t *s, int src, const uint8_t *v, int n, int64_t now)
{
    if (n < 1 || n > MS_MAX || (src != MS_SRC_PHONE && src != MS_SRC_MIC)) return false;
    if (src == MS_SRC_MIC && music_spec_phone_fresh(s, now)) return false;   // 手机优先
#ifdef ESP_PLATFORM
    if (s->spec_src != src) ESP_LOGI("spec", "#SV 来源：%s", src == MS_SRC_PHONE ? "手机" : "麦克风");
#endif
    s->spec_src = (uint8_t)src;
    s->spec_n = (uint8_t)n;
    memcpy(s->spec, v, n);
    s->spec_ms = now;
    return true;
}

int music_spec_source(const ride_state_t *s, int64_t now)
{
    if (s->spec_src == MS_SRC_NONE || s->spec_n == 0 || now - s->spec_ms >= MS_FRESH_MS) return MS_SRC_NONE;
    return s->spec_src;
}

// ---------------- 频段、自动增益、平滑 ----------------

static float band_edge(int j, int nb, float hi) { return MS_F_LO * powf(hi / MS_F_LO, (float)j / nb); }

static float band_hi(int nbins, float bin_hz)
{
    float top = (nbins - 1) * bin_hz;
    return top < MS_F_HI ? top : MS_F_HI;
}

void ms_bands(const float *mag, int nbins, float bin_hz, int nb, float *out)
{
    float hi = band_hi(nbins, bin_hz);
    for (int j = 0; j < nb; j++) {
        float lo_f = band_edge(j, nb, hi), hi_f = band_edge(j + 1, nb, hi);
        int k0 = (int)ceilf(lo_f / bin_hz), k1 = (int)ceilf(hi_f / bin_hz);   // [k0, k1)
        if (k1 > nbins) k1 = nbins;
        float sum = 0;
        int cnt = 0;
        for (int k = k0; k < k1; k++, cnt++) sum += mag[k] * mag[k];
        if (cnt == 0) {   // 低频段比一个 FFT 点还窄：取离段中心最近的点
            int k = (int)lroundf(sqrtf(lo_f * hi_f) / bin_hz);
            if (k >= nbins) k = nbins - 1;
            out[j] = mag[k];
        } else {
            out[j] = sqrtf(sum / cnt);
        }
    }
}

void ms_agc_init(ms_agc_t *a, float floor_db)
{
    memset(a, 0, sizeof *a);
    a->floor_db = floor_db;
    a->peak_db = floor_db + MS_AGC_RANGE_DB;
}

bool ms_agc_step(ms_agc_t *a, const float *band, int nb, float dt, uint8_t *out)
{
    if (nb > MS_MAX) nb = MS_MAX;
    if (dt < 0) dt = 0;
    if (dt > 1) dt = 1;
    float db[MS_MAX], mx = -1000, raw = -1000;
    for (int j = 0; j < nb; j++) {
        // 按段的序号补倾斜：段是对数等分的，序号就正比于倍频程数
        float oct = (float)j / nb * log2f(MS_F_HI / MS_F_LO);
        float d = 20 * log10f(band[j] + 1e-9f);
        if (d > raw) raw = d;
        db[j] = d + MS_TILT_DB * oct;
        if (db[j] > mx) mx = db[j];
    }
    if (mx > a->peak_db) a->peak_db = mx;
    else a->peak_db -= MS_AGC_FALL_DB * dt;
    float min_peak = a->floor_db + MS_AGC_RANGE_DB / 3;   // 峰值不落到底噪附近，免得把底噪放满
    if (a->peak_db < min_peak) a->peak_db = min_peak;
    bool quiet = raw < a->floor_db;   // 安静按没补倾斜的看，补了倾斜底噪在高频段会冒出来
    float up = 1 - expf(-dt / MS_UP_S), down = 1 - expf(-dt / MS_DOWN_S);
    bool any = false;
    for (int j = 0; j < nb; j++) {
        float t = quiet ? 0 : (db[j] - (a->peak_db - MS_AGC_RANGE_DB)) / MS_AGC_RANGE_DB;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        a->lvl[j] += (t - a->lvl[j]) * (t > a->lvl[j] ? up : down);
        if (t == 0 && a->lvl[j] < 0.004f) a->lvl[j] = 0;   // 指数衰减到不了 0，最后一点直接归零
        int o = (int)lroundf(a->lvl[j] * 255);
        out[j] = (uint8_t)(o < 0 ? 0 : o > 255 ? 255 : o);
        if (out[j]) any = true;
    }
    return any;
}

void ms_fft_mag(const int16_t *pcm, int n, float *re, float *im, float *mag)
{
    const float PI = 3.14159265358979f;
    for (int i = 0; i < n; i++) {
        float w = 0.5f - 0.5f * cosf(2 * PI * i / (n - 1));
        re[i] = pcm[i] / 32768.0f * w;
        im[i] = 0;
    }
    // 位反转
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
        }
    }
    // 蝶形：每级的旋转因子用递推，免得每点都算三角函数
    for (int len = 2; len <= n; len <<= 1) {
        float ang = -2 * PI / len, wpr = cosf(ang), wpi = sinf(ang);
        for (int i = 0; i < n; i += len) {
            float wr = 1, wi = 0;
            for (int k = 0; k < len / 2; k++) {
                int a = i + k, b = a + len / 2;
                float tr = re[b] * wr - im[b] * wi, ti = re[b] * wi + im[b] * wr;
                re[b] = re[a] - tr; im[b] = im[a] - ti;
                re[a] += tr; im[a] += ti;
                float t = wr;
                wr = wr * wpr - wi * wpi;
                wi = t * wpi + wi * wpr;
            }
        }
    }
    for (int k = 0; k <= n / 2; k++) mag[k] = sqrtf(re[k] * re[k] + im[k] * im[k]);
}

// ---------------- 表盘显示 ----------------

void ms_view_reset(ms_view_t *v) { memset(v, 0, sizeof *v); }

bool ms_view_never(const ride_state_t *s) { return s->spec_src == MS_SRC_NONE; }

bool ms_view_step(ms_view_t *v, const ride_state_t *s, int64_t now)
{
    int src = music_spec_source(s, now);
    if (s->spec_n > 0 && (src != MS_SRC_NONE || v->n == 0)) v->n = s->spec_n > MS_MAX ? MS_MAX : s->spec_n;
    for (int i = 0; i < MS_MAX; i++) v->t[i] = (src != MS_SRC_NONE && i < v->n) ? s->spec[i] / 255.0f : 0;
    bool snap = v->ms == 0;
    float dt = snap ? 0 : (now - v->ms) / 1000.0f;
    if (dt < 0) dt = 0;
    if (dt > 0.3f) dt = 0.3f;
    float up = 1 - expf(-dt / MS_VIEW_UP_S), down = 1 - expf(-dt / MS_VIEW_DOWN_S);
    float diff = 0;
    for (int i = 0; i < MS_MAX; i++) {
        if (snap) v->v[i] = v->t[i];
        else v->v[i] += (v->t[i] - v->v[i]) * (v->t[i] > v->v[i] ? up : down);
        float d = fabsf(v->t[i] - v->v[i]);
        if (d > diff) diff = d;
    }
    bool moving = src != MS_SRC_NONE || diff > 0.003f;
    if (!moving) memcpy(v->v, v->t, sizeof v->v);
    v->ms = now ? now : 1;
    return moving;
}

float ms_view_at(const ms_view_t *v, float x)
{
    if (v->n <= 0) return 0;
    if (v->n == 1) return v->v[0];
    if (x < 0) x = 0;
    if (x > 1) x = 1;
    float f = x * (v->n - 1);
    int i = (int)f;
    if (i >= v->n - 1) i = v->n - 2;
    float u = f - i;
    float p0 = v->v[i > 0 ? i - 1 : 0], p1 = v->v[i], p2 = v->v[i + 1], p3 = v->v[i + 2 < v->n ? i + 2 : v->n - 1];
    float r = p1 + 0.5f * u * (p2 - p0 + u * (2 * p0 - 5 * p1 + 4 * p2 - p3 + u * (3 * (p1 - p2) + p3 - p0)));
    return r < 0 ? 0 : r > 1 ? 1 : r;
}

// ---------------- 其他 ----------------

bool music_spec_demo(void)
{
#if defined(CONFIG_S3GATE_DEMO) || !defined(ESP_PLATFORM)
    return true;
#else
    return false;
#endif
}

static atomic_bool s_want;
void music_spec_want(bool on) { atomic_store(&s_want, on); }
bool music_spec_wanted(void) { return atomic_load(&s_want); }

static _Atomic int64_t s_phone_ms;
int64_t music_spec_phone_ms(void) { return atomic_load(&s_phone_ms); }

#ifdef ESP_PLATFORM
typedef struct {
    uint8_t v[MS_MAX];
    int n;
    int64_t now;
} phone_ctx_t;

static void phone_fn(ride_state_t *s, void *ctx)
{
    const phone_ctx_t *c = ctx;
    s->phone_msg_ms = c->now;
    music_spec_apply(s, MS_SRC_PHONE, c->v, c->n, c->now);
}

void music_spec_on_phone(const uint8_t *p, size_t n, int64_t now)
{
    phone_ctx_t c = {.now = now};
    c.n = music_spec_parse(p, n, c.v);
    if (c.n <= 0) return;
    atomic_store(&s_phone_ms, now);
    ride_state_update(phone_fn, &c);
}
#endif
