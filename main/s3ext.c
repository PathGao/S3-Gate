#include "s3ext.h"
#include "climb_view.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// 十进制整数字段 [s, end)，可带负号，整段都得是数字
static bool parse_int(const char *s, const char *end, int *out)
{
    if (s >= end || end - s > 11) return false;
    bool neg = *s == '-';
    if (neg && ++s >= end) return false;
    long long v = 0;
    for (; s < end; s++) {
        if (*s < '0' || *s > '9') return false;
        v = v * 10 + (*s - '0');
    }
    if (v > 0x7FFFFFFF) return false;
    *out = (int)(neg ? -v : v);
    return true;
}

// *q 指着逗号：读到下一个逗号（或 end）的整数，*q 移到下一个逗号或 end
static bool next_int(const char **q, const char *end, int *out)
{
    if (*q >= end || **q != ',') return false;
    const char *s = *q + 1;
    const char *e = memchr(s, ',', end - s);
    if (!e) e = end;
    if (!parse_int(s, e, out)) return false;
    *q = e;
    return true;
}

// 连续读 n 个整数，读完必须正好到 end
static bool ints(const char *q, const char *end, int *v, int n)
{
    for (int i = 0; i < n; i++)
        if (!next_int(&q, end, &v[i])) return false;
    return q == end;
}

static bool starts(const char *s, size_t len, const char *pre)
{
    size_t n = strlen(pre);
    return len >= n && memcmp(s, pre, n) == 0;
}

static void trim(const uint8_t *p, size_t n, const char **s, const char **end)
{
    if (n > 511) n = 511;  // 同 motonav_parse_text
    *s = (const char *)p;
    *end = *s + n;
    while (*s < *end && (unsigned char)**s <= ' ') (*s)++;
    while (*end > *s && (unsigned char)(*end)[-1] <= ' ') (*end)--;
}

bool s3ext_is_ext(const uint8_t *p, size_t n)
{
    const char *s, *end;
    trim(p, n, &s, &end);
    return end - s >= 2 && s[0] == '#' && (s[1] == 'S' || s[1] == 'C');
}

// 逗号后到 end 的一段原样拷进 dst（不含逗号），太长返回 false
static bool copy_field(const char *s, const char *end, char *dst, size_t cap)
{
    size_t n = end - s;
    if (n == 0 || n >= cap) return false;
    memcpy(dst, s, n);
    dst[n] = 0;
    return true;
}

void s3ext_parse(const uint8_t *p, size_t n, s3_msg_t *m)
{
    memset(m, 0, sizeof *m);
    m->kind = S3_NONE;
    const char *s, *end;
    trim(p, n, &s, &end);
    size_t len = end - s;
    int v[11];

    if (starts(s, len, "#SH,")) {
        const char *c = memchr(s + 4, ',', end - s - 4);
        if (!c || !parse_int(s + 4, c, &m->proto) || m->proto < 1) return;
        size_t vl = end - c - 1;
        if (vl > sizeof m->app_ver - 1) vl = sizeof m->app_ver - 1;
        memcpy(m->app_ver, c + 1, vl);
        m->kind = S3_HELLO;
    } else if (starts(s, len, "#SM,")) {
        if (ints(s + 3, end, v, 1) && v[0] >= 0 && v[0] <= 2) {
            m->mode = v[0];
            m->kind = S3_MODE;
        }
    } else if (starts(s, len, "#SD,")) {
        if (ints(s + 3, end, v, 2) && v[0] >= 0 && v[0] <= 2 && v[1] >= 0 && v[1] < 100) {
            m->mode = v[0];
            m->dial = v[1];
            m->kind = S3_DIAL;
        }
    } else if (len == 4 && starts(s, len, "#SP?")) {
        m->kind = S3_PAL_QUERY;
    } else if (starts(s, len, "#SP,")) {
        if (ints(s + 3, end, v, 3) && v[0] >= 0 && v[0] <= 2 && v[1] >= 0 && v[1] < 100 && v[2] >= 0 && v[2] < 100) {
            m->mode = v[0];
            m->dial = v[1];
            m->pal = v[2];
            m->kind = S3_PAL;
        }
    } else if (len == 4 && starts(s, len, "#SK?")) {
        m->kind = S3_SET_QUERY;
    } else if (starts(s, len, "#SK,")) {
        const char *k = s + 4, *c = memchr(k, ',', end - k);
        if (c && copy_field(k, c, m->key, sizeof m->key) && copy_field(c + 1, end, m->val, sizeof m->val))
            m->kind = S3_SET;
    } else if (starts(s, len, "#SG,")) {
        if (ints(s + 3, end, m->gps, 5)) m->kind = S3_GPS;
    } else if (starts(s, len, "#SR,")) {
        if (ints(s + 3, end, v, 1) && v[0] >= 1) {
            m->item = v[0];
            m->kind = S3_RESET;
        }
    } else if (starts(s, len, "#SU,")) {
        if (ints(s + 3, end, v, 1) && v[0] >= 0 && v[0] <= 0xFF) {
            m->mask = v[0];
            m->kind = S3_SUB;
        }
    } else if (starts(s, len, "#CG,")) {
        if (ints(s + 3, end, v, 2) && v[1] >= 0 && v[1] <= 2 && v[0] >= -1000 && v[0] <= 1000) {
            m->grade_x10 = v[0];
            m->grade_q = v[1];
            m->kind = S3_GRADE;
        }
    } else if (starts(s, len, "#CS,")) {
        if (ints(s + 3, end, m->cs, 11) && m->cs[0] >= 0 && m->cs[0] <= 3) m->kind = S3_CLIMB;
    } else if (starts(s, len, "#CP,")) {
        const char *q = s + 3;
        int first;
        if (!next_int(&q, end, &m->pid) || !next_int(&q, end, &m->n) || !next_int(&q, end, &m->start_m) ||
            !next_int(&q, end, &m->step_m) || !next_int(&q, end, &first))
            return;
        if (m->n < 2 || m->n > S3_PROFILE_MAX || m->step_m <= 0 || m->start_m < 0) return;
        m->dm[0] = first;
        for (int i = 1; i < m->n; i++) {
            int d;
            if (!next_int(&q, end, &d)) return;  // 点数对不上：整条不要
            m->dm[i] = m->dm[i - 1] + d;
        }
        if (q == end) m->kind = S3_PROFILE;
    } else if (len == 3 && starts(s, len, "#CC")) {
        m->kind = S3_CLIMB_CLEAR;
    } else if (len == 3 && starts(s, len, "#SA")) {
        m->kind = S3_NAV_ALIVE;
    } else if (len == 5 && starts(s, len, "#SN,0")) {
        m->kind = S3_NOTE_CLEAR;
    } else if (starts(s, len, "#SN,")) {
        if (ints(s + 3, end, v, 3) && v[0] >= 1 && v[0] <= 255 && v[1] >= 0 && v[1] <= 255 && v[2] >= 0 && v[2] <= 255) {
            m->note_id = v[0];
            m->note_app = v[1];
            m->note_flags = v[2];
            m->kind = S3_NOTE;
        }
    } else if (starts(s, len, "#SC,")) {
        // #SC,0 / #SC,旋向 / #SC,旋向,出口转角
        if (ints(s + 3, end, v, 1) && v[0] >= 0 && v[0] <= 2) {
            m->ring = v[0];
            m->kind = S3_RING;
        } else if (ints(s + 3, end, v, 2) && (v[0] == 1 || v[0] == 2) && v[1] >= -180 && v[1] <= 180) {
            m->ring = v[0];
            m->ring_has_exit = true;
            m->ring_exit = v[1];
            m->kind = S3_RING;
        }
    } else if (len == 4 && starts(s, len, "#SL?")) {
        m->kind = S3_DLIST_QUERY;
    } else if (starts(s, len, "#SL,")) {
        // #SL,模式,0 / #SL,模式,总数,起点,十六进制（2 位一个，1..S3_DL_CHUNK 个）
        if (ints(s + 3, end, v, 2) && v[0] >= 0 && v[0] <= 2 && v[1] == 0) {
            m->mode = v[0];
            m->kind = S3_DLIST;
            return;
        }
        const char *q = s + 3;
        if (!next_int(&q, end, &v[0]) || !next_int(&q, end, &v[1]) || !next_int(&q, end, &v[2])) return;
        if (q >= end || *q != ',' || v[0] < 0 || v[0] > 2 || v[1] < 1 || v[1] > S3_DL_MAX || v[2] < 0) return;
        const char *h = q + 1;
        int hn = (int)(end - h);
        if (hn < 2 || hn % 2 || hn / 2 > S3_DL_CHUNK || v[2] + hn / 2 > v[1]) return;
        for (int i = 0; i < hn / 2; i++) {
            int b = 0;
            for (int j = 0; j < 2; j++) {
                char c = h[i * 2 + j];
                int x = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                if (x < 0) return;
                b = b * 16 + x;
            }
            m->dl[i] = (uint8_t)b;
        }
        m->mode = v[0];
        m->dl_total = v[1];
        m->dl_off = v[2];
        m->dl_n = hn / 2;
        m->kind = S3_DLIST;
    } else if (len == 4 && starts(s, len, "#SB?")) {
        m->kind = S3_BIND_QUERY;
    } else if (starts(s, len, "#SB,")) {
        // #SB,类[,MAC[,名字]]：名字只给手机自己看，仪表不存
        const char *k = s + 4, *c = memchr(k, ',', end - k);
        const char *ke = c ? c : end;
        int sb = s3ext_sb_find(k, ke - k);
        if (sb < 0) return;
        m->sb = sb;
        if (c) {
            const char *ms = c + 1, *me = memchr(ms, ',', end - ms);
            if (!me) me = end;
            if (!s3ext_mac_parse(ms, me - ms, m->mac)) return;
            m->has_mac = true;
        }
        m->kind = S3_BIND;
    }
}

// ================= 传感器绑定 =================

static const char *const SB_NAMES[S3_SB_COUNT] = {"csc", "hr", "pwr", "obd", "bms", "tpms"};

const char *s3ext_sb_name(int sb) { return sb >= 0 && sb < S3_SB_COUNT ? SB_NAMES[sb] : NULL; }

int s3ext_sb_find(const char *s, size_t n)
{
    for (int i = 0; i < S3_SB_COUNT; i++)
        if (strlen(SB_NAMES[i]) == n && memcmp(SB_NAMES[i], s, n) == 0) return i;
    return -1;
}

static int hexv(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

bool s3ext_mac_parse(const char *s, size_t n, uint8_t mac[6])
{
    if (n != 17) return false;
    for (int i = 0; i < 6; i++) {
        int hi = hexv(s[i * 3]), lo = hexv(s[i * 3 + 1]);
        if (hi < 0 || lo < 0 || (i < 5 && s[i * 3 + 2] != ':')) return false;
        mac[i] = (uint8_t)(hi << 4 | lo);
    }
    return true;
}

void s3ext_mac_fmt(const uint8_t mac[6], char out[18])
{
    snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

static void climb_clear(ride_state_t *s)
{
    s->climb_state = 0;
    s->climb_ms = 0;
    s->climb_pid = -1;
    s->climb_idx = s->climb_cnt = -1;
    s->climb_len_m = s->climb_done_m = s->climb_left_m = s->climb_asc_left_m = s->climb_to_start_m = -1;
    s->climb_avg_x10 = s->climb_left_avg_x10 = -1;
    s->climb_cs_done_m = s->climb_cs_left_m = -1;
    s->climb_cs_wheel_m = -1;
    s->profile_n = 0;
    s->profile_id = -1;
    s->grade_ahead = NAN;
}

void s3ext_apply(ride_state_t *s, const s3_msg_t *m, int64_t now)
{
    switch (m->kind) {
    case S3_MODE:
        s->req_mode = m->mode;
        break;
    case S3_DIAL:
        s->req_dial_mode = m->mode;
        s->req_dial = m->dial;
        break;
    case S3_PAL:
        s->req_pal_mode = m->mode;
        s->req_pal_dial = m->dial;
        s->req_pal = m->pal;
        break;
    case S3_GPS:
        s->gps_ms = now;
        s->alt_ok = m->gps[0] != -1;
        s->alt_m = m->gps[0] / 10.0f;
        s->gps_sats = m->gps[1];
        s->hdop = m->gps[2] < 0 ? -1 : m->gps[2] / 10.0f;
        s->gps_acc_m = m->gps[3];
        s->asc_m = m->gps[4];
        break;
    case S3_GRADE:
        s->grade_x10 = m->grade_x10;
        s->grade_q = m->grade_q;
        s->grade_ms = now;
        break;
    case S3_CLIMB: {
        const int *c = m->cs;
        s->climb_state = c[0];
        s->climb_pid = c[1];
        s->climb_idx = c[2];
        s->climb_cnt = c[3];
        s->climb_len_m = c[4];
        s->climb_avg_x10 = c[5];
        s->climb_cs_done_m = c[6];
        s->climb_cs_left_m = c[7];
        s->climb_asc_left_m = c[8];
        s->climb_left_avg_x10 = c[9];
        s->climb_to_start_m = c[10];
        s->climb_ms = now;
        s->climb_cs_wheel_m = s->csc_connected ? s->wheel_m : -1;
        climb_view_wheel(s);
        break;
    }
    case S3_PROFILE:
        s->profile_id = m->pid;
        s->profile_n = m->n;
        s->profile_start_m = m->start_m;
        s->profile_step_m = m->step_m;
        memcpy(s->profile_dm, m->dm, sizeof(int32_t) * m->n);
        s->grade_ahead = climb_view_grade_ahead(s);
        break;
    case S3_CLIMB_CLEAR:
        climb_clear(s);
        break;
    case S3_NOTE:
        s->note_on = true;
        s->note_id = (uint8_t)m->note_id;
        s->note_app = (uint8_t)(m->note_app <= S3_NOTE_APP_MAX ? m->note_app : 0);
        s->note_flags = (uint8_t)m->note_flags;
        s->note_ms = now;
        break;
    case S3_RING:
        s->nav_ring = (uint8_t)m->ring;
        s->nav_ring_has_exit = m->ring_has_exit;
        s->nav_ring_exit = m->ring_has_exit ? m->ring_exit : 0;
        break;
    case S3_NOTE_CLEAR:
        s->note_on = false;
        break;
    case S3_NAV_ALIVE:
        if (s->nav_active) s->nav_alive_ms = now;   // 导航开始前来的不算
        break;
    default:
        break;
    }
}

int s3ext_night(int cfg, bool known, bool phone)
{
    if (cfg == 1) return 0;
    if (cfg == 2) return 1;
    return known ? (phone ? 1 : 0) : -1;
}

bool s3ext_note_live(const ride_state_t *s, int64_t now)
{
    return s->note_on && s->phone_connected && s->note_id && now - s->note_ms >= 0 && now - s->note_ms < S3_NOTE_SHOW_MS;
}

void s3ext_reset_trip(ride_state_t *s)
{
    s->trip_km = 0;
    s->ride_s = 0;
    s->max_kmh = 0;
    memset(s->zone_s, 0, sizeof s->zone_s);
}

// ================= 仪表 → 手机 =================

static int done(int r, size_t n)
{
    return r < 0 || (size_t)r >= n ? -1 : r;
}

int s3ext_fmt_hello(char *buf, size_t n, const s3_hello_t *h)
{
    return done(snprintf(buf, n, "G,H,%d,%s,%d,%d,%d,%d,%x,%d/%d/%d", S3_PROTO, h->fw, h->mode, h->dial[0],
                         h->dial[1], h->dial[2], S3_CAPS, h->count[0], h->count[1], h->count[2]),
                n);
}

static int rnd(float v) { return (int)lroundf(v); }
static int or_none(bool ok, float v) { return ok && !isnan(v) ? rnd(v) : -1; }

int s3ext_fmt_lr(char *buf, size_t n, const ride_state_t *s, int64_t now)
{
    bool spd = s->speed_src != SPD_NONE;
    return done(snprintf(buf, n, "G,LR,%lld,%d,%d,%d,%u,%d,%d,%d,%d,%d", (long long)now,
                         spd ? rnd(s->speed_kmh * 10) : -1, (int)s->speed_src, rnd(s->trip_km * 1000),
                         (unsigned)s->ride_s, rnd(s->max_kmh * 10), or_none(s->csc_connected, s->cadence_rpm),
                         s->has_hr ? s->hr_bpm : -1, s->has_power ? s->power_w : -1,
                         s->has_power && s->power_bal ? s->power_bal : -1),
                n);
}

int s3ext_fmt_lm(char *buf, size_t n, const ride_state_t *s, int64_t now)
{
    bool on = s->model_on;
    return done(snprintf(buf, n, "G,LM,%lld,%d,%d,%d,%d,%d,%d,%d,%d,%d", (long long)now, or_none(on, s->wbal_j),
                         on && s->zone ? s->zone : -1, or_none(on, s->tgt_lo_w), or_none(on, s->tgt_hi_w),
                         on ? s->shift_dir : 0, on && s->gear_f ? s->gear_f : -1, on && s->gear_r ? s->gear_r : -1,
                         on && s->tgt_cad ? s->tgt_cad : -1, or_none(on && s->pwr_est, s->power_est_w)),
                n);
}

int s3ext_fmt_lg(char *buf, size_t n, const ride_state_t *s, int64_t now)
{
    // 倾角 x10：没有时 -1（协议原定；-0.1° 也是 -1，App 那边按「没有」处理也只差 0.1°）
    return done(snprintf(buf, n, "G,LG,%lld,%d,%d,%d", (long long)now, s->has_lean ? rnd(s->lean_deg * 10) : -1,
                         s->has_g ? rnd(s->g_lat * 100) : -1,
                         s->has_g ? rnd(s->g_lon * 100) : -1),
                n);
}

int s3ext_fmt_wheel(char *buf, size_t n, const ride_state_t *s)
{
    return done(snprintf(buf, n, "D,%d", rnd(s->wheel_m)), n);
}

int s3ext_fmt_pal(char *buf, size_t n, int mode, int dial, int pal)
{
    return done(snprintf(buf, n, "G,P,%d,%d,%d", mode, dial, pal), n);
}

int s3ext_fmt_dlist(char *buf, size_t n, int mode, bool custom, const uint8_t *l, int total, int off)
{
    if (total < 1 || off < 0 || off >= total) return -1;
    int k = total - off < S3_DL_CHUNK ? total - off : S3_DL_CHUNK;
    int w = snprintf(buf, n, "G,DL,%d,%d,%d,%d,", mode, custom ? 1 : 0, total, off);
    if (w < 0 || (size_t)w + (size_t)k * 2 >= n) return -1;
    for (int i = 0; i < k; i++) w += snprintf(buf + w, n - (size_t)w, "%02x", l[off + i]);
    return w;
}

int s3ext_fmt_mapstyle(char *buf, size_t n, const s3_mapstyle_t *m, uint16_t *tok)
{
    *tok = 0;
    if (!m) return done(snprintf(buf, n, "G,MS,0"), n);
    char body[200];
    int r = done(snprintf(body, sizeof body, "%d,%d,%d,%d,%d,%d,%d,%d,%06x,%06x,%06x,%06x,%06x,%06x,%06x,%06x,%d,%d,%d,%d",
                          m->x, m->y, m->w, m->h, m->clip_r, m->car_x, m->car_y, rnd(m->m_px * 100),
                          (unsigned)(m->col[0] & 0xFFFFFF), (unsigned)(m->col[1] & 0xFFFFFF), (unsigned)(m->col[2] & 0xFFFFFF),
                          (unsigned)(m->col[3] & 0xFFFFFF), (unsigned)(m->off & 0xFFFFFF), (unsigned)(m->route & 0xFFFFFF),
                          (unsigned)(m->edge & 0xFFFFFF), (unsigned)(m->passed & 0xFFFFFF), m->route_w, m->edge_w,
                          m->passed_w ? m->passed_w : m->route_w, (m->show_passed ? 1 : 0) | (m->dest ? 2 : 0)),
                 sizeof body);
    if (r < 0) return -1;
    uint32_t h = 2166136261u;
    for (const unsigned char *c = (const unsigned char *)body; *c; c++) h = (h ^ *c) * 16777619u;
    uint16_t t = (uint16_t)(h ^ (h >> 16));
    *tok = t ? t : 1;
    return done(snprintf(buf, n, "G,MS,%u,%s", *tok, body), n);
}

uint16_t s3ext_mapstyle_gtok(const s3_mapstyle_t *m)
{
    char body[96];
    if (done(snprintf(body, sizeof body, "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d", m->x, m->y, m->w, m->h, m->clip_r, m->car_x,
                      m->car_y, rnd(m->m_px * 100), m->route_w, m->edge_w, m->passed_w ? m->passed_w : m->route_w,
                      (m->show_passed ? 1 : 0) | (m->dest ? 2 : 0)),
             sizeof body) < 0)
        return 1;
    uint32_t h = 2166136261u;
    for (const unsigned char *c = (const unsigned char *)body; *c; c++) h = (h ^ *c) * 16777619u;
    uint16_t t = (uint16_t)(h ^ (h >> 16));
    return t ? t : 1;
}

int s3ext_fmt_bind(char *buf, size_t n, int sb, const uint8_t *mac, int state)
{
    const char *name = s3ext_sb_name(sb);
    if (!name) return -1;
    char m[18] = "";
    if (mac) s3ext_mac_fmt(mac, m);
    return done(snprintf(buf, n, "G,B,%s,%s,%d", name, m, state), n);
}

// ================= 电量 V, =================

void s3ext_batt_reset(s3_batt_t *b) { b->sent = false; }

static void batt_fields(const ride_state_t *s, int *pct, int *chg, int *usb, int *mv)
{
    *pct = s->sys_batt ? s->sys_batt_pct : -1;
    *mv = s->sys_batt ? rnd(s->sys_batt_v * 1000) : -1;
    *chg = s->sys_charging ? 1 : 0;
    *usb = s->sys_usb ? 1 : 0;
}

int s3ext_fmt_batt(char *buf, size_t n, const ride_state_t *s)
{
    int pct, chg, usb, mv;
    batt_fields(s, &pct, &chg, &usb, &mv);
    return done(snprintf(buf, n, "V,%d,%d,%d,%d", pct, chg, usb, mv), n);
}

int s3ext_batt_due(s3_batt_t *b, const ride_state_t *s, int64_t now, char *buf, size_t n)
{
    int pct, chg, usb, mv;
    batt_fields(s, &pct, &chg, &usb, &mv);
    bool changed = !b->sent || pct != b->pct || chg != b->chg || usb != b->usb;
    if (!changed && now - b->ms < S3_BATT_EVERY_MS) return 0;
    int r = s3ext_fmt_batt(buf, n, s);
    if (r <= 0) return 0;
    b->sent = true;
    b->pct = pct;
    b->chg = chg;
    b->usb = usb;
    b->ms = now;
    return r;
}

// ================= 本连接状态 =================

void s3ext_link_reset(s3_link_t *l)
{
    l->ext = false;
    l->sub = 0;
}

void s3ext_link_feed(s3_link_t *l, const s3_msg_t *m)
{
    if (m->kind == S3_HELLO) {
        l->ext = true;
        l->sub = 0;
    } else if (m->kind == S3_SUB && l->ext) {
        l->sub = (uint8_t)m->mask;
    }
}

bool s3ext_link_may_send(const s3_link_t *l, const char *msg)
{
    bool ours = (msg[0] == 'G' || msg[0] == 'D') && msg[1] == ',';
    return !ours || l->ext;
}

int s3ext_tick_msgs(const s3_link_t *l, const ride_state_t *s, bool bike, int64_t now, char out[][S3_MSG_LEN])
{
    int k = 0;
    if (!l->ext) return 0;
    if ((l->sub & S3_SUB_LR) && s3ext_fmt_lr(out[k], S3_MSG_LEN, s, now) > 0) k++;
    if ((l->sub & S3_SUB_LM) && bike && s3ext_fmt_lm(out[k], S3_MSG_LEN, s, now) > 0) k++;
    if (bike && s->csc_connected && s3ext_fmt_wheel(out[k], S3_MSG_LEN, s) > 0) k++;
    return k;
}

// ================= 设置键 =================

typedef struct {
    const char *name;
    int32_t lo, hi, def;
} key_def_t;

// 0 = 没填 的键（hrm ftp cp wp base）下限写 0，校验时 0 也放行
static const key_def_t KEYS[S3K_NUM_COUNT] = {
    [S3K_BR] = {"br", 5, 100, 80},
    [S3K_VOL] = {"vol", 0, 100, 60},
    [S3K_SLP] = {"slp", 0, 3600, 120},
    [S3K_UN] = {"un", 0, 1, 0},
    [S3K_NIG] = {"nig", 0, 2, 0},
    [S3K_WHL] = {"whl", 1000, 3000, 2105},
    [S3K_HRM] = {"hrm", 100, 230, 0},
    [S3K_FTP] = {"ftp", 50, 2000, 0},
    [S3K_CP] = {"cp", 50, 2000, 0},
    [S3K_WP] = {"wp", 1000, 100000, 0},
    [S3K_FIT] = {"fit", 0, 0x7FFFFFFF, 0},
    [S3K_KG] = {"kg", 200, 2500, 700},       // x10
    [S3K_BKG] = {"bkg", 30, 500, 90},        // x10
    [S3K_CDA] = {"cda", 100, 1000, 320},     // x1000
    [S3K_CRR] = {"crr", 10, 300, 50},        // x10000
    [S3K_BASE] = {"base", 50, 2000, 0},
    // 油箱 L：0 = 没填，续航显示「--」（main/fuel.h）
    [S3K_TANK] = {"tank", 20, 150, 0},
    [S3K_FUEL] = {"fuel", 0, 1, 0},
    [S3K_AL_COOL] = {"al_cool", 50, 150, 0},
    [S3K_AL_VOLT] = {"al_volt", 50, 200, 0},
    [S3K_AL_RPM] = {"al_rpm", 1000, 12000, 0},
    [S3K_SH_UP] = {"sh_up", 1000, 12000, 0},
    [S3K_SH_DN] = {"sh_dn", 500, 12000, 0},
    [S3K_CTMP] = {"ctmp", 0, 1, 0},
    // 车内温度偏移 x10 ℃：片上温度减这么多当车内温度。默认 6 ℃ 是估的，没实测：
    // 整机（ESP32-S3 240 MHz + 蓝牙 + AMOLED 常亮）约 0.5 W，小板子在不流动的空气里通常比环境高 5–8 ℃，取中间。
    // 装车后对着温度计实测一次再改（docs/data-sources.md 3.4）
    [S3K_CTOF] = {"ctof", 0, 200, 60},
    // 默认油耗 x10 L/100km：车没有 MAF（PID 0x10）时续航按它算。0 = 没填，按 8.0
    [S3K_L100] = {"l100", 30, 300, 0},
    // 夜间亮度 %（G2 自动亮度，main/autobri.h）：夜间用它，白天用 br。0 = 关掉自动亮度，日夜都用 br
    [S3K_BRN] = {"brn", 5, 100, 30},
};

const char *s3cfg_name(int key)
{
    if (key >= 0 && key < S3K_NUM_COUNT) return KEYS[key].name;
    if (key == S3K_DT) return "dt";
    if (key == S3K_GR) return "gr";
    return NULL;
}

void s3cfg_defaults(s3_cfg_t *c)
{
    memset(c, 0, sizeof *c);
    for (int i = 0; i < S3K_NUM_COUNT; i++) c->v[i] = KEYS[i].def;
}

int s3cfg_find(const char *name)
{
    for (int i = 0; i < S3K_COUNT; i++)
        if (strcmp(s3cfg_name(i), name) == 0) return i;
    return -1;
}

// 可以写 0 表示「没填 / 关」的键
static bool zero_ok(int k)
{
    return k == S3K_HRM || k == S3K_FTP || k == S3K_CP || k == S3K_WP || k == S3K_BASE || k == S3K_AL_COOL ||
           k == S3K_AL_VOLT || k == S3K_AL_RPM || k == S3K_SH_UP || k == S3K_SH_DN || k == S3K_TANK || k == S3K_L100 || k == S3K_BRN;
}

// "a/b/c"：1..max 个 lo..hi 的整数
static int parse_list(const char *s, const char *end, int *out, int max, int lo, int hi)
{
    int n = 0;
    while (s < end) {
        const char *e = memchr(s, '/', end - s);
        if (!e) e = end;
        int v;
        if (n >= max || !parse_int(s, e, &v) || v < lo || v > hi) return -1;
        out[n++] = v;
        s = e == end ? end : e + 1;
        if (e != end && s == end) return -1;  // 末尾多一个 /
    }
    return n;
}

static int cmp_up(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
static int cmp_down(const void *a, const void *b) { return *(const int *)b - *(const int *)a; }

bool s3cfg_parse_dt(const char *dt, uint8_t *rings, uint8_t *n_front, uint8_t *cogs, uint8_t *n_rear)
{
    const char *end = dt + strlen(dt), *c = memchr(dt, ':', end - dt);
    if (!c) return false;
    int f[3], r[13];
    int nf = parse_list(dt, c, f, 3, 5, 80), nr = parse_list(c + 1, end, r, 13, 5, 80);
    if (nf < 1 || nr < 1) return false;
    qsort(f, nf, sizeof f[0], cmp_up);
    qsort(r, nr, sizeof r[0], cmp_down);
    for (int i = 0; i < nf; i++) rings[i] = f[i];
    for (int i = 0; i < nr; i++) cogs[i] = r[i];
    *n_front = nf;
    *n_rear = nr;
    return true;
}

bool s3cfg_set(s3_cfg_t *c, int key, const char *val)
{
    if (key == S3K_DT) {
        uint8_t a[3], b[13], na, nb;
        if (val[0] && !s3cfg_parse_dt(val, a, &na, b, &nb)) return false;  // 空串 = 清掉
        if (strlen(val) >= sizeof c->dt) return false;
        strcpy(c->dt, val);
        return true;
    }
    if (key == S3K_GR) {
        int r[8];
        if (val[0] && parse_list(val, val + strlen(val), r, 8, 1, 1000000) < 1) return false;
        if (strlen(val) >= sizeof c->gr) return false;
        strcpy(c->gr, val);
        return true;
    }
    if (key < 0 || key >= S3K_NUM_COUNT) return false;
    int v;
    if (!parse_int(val, val + strlen(val), &v)) return false;
    if (!(v == 0 && zero_ok(key)) && (v < KEYS[key].lo || v > KEYS[key].hi)) return false;
    c->v[key] = v;
    return true;
}

int s3cfg_fmt(char *buf, size_t n, const s3_cfg_t *c, int key)
{
    if (key == S3K_DT) return done(snprintf(buf, n, "G,K,dt,%s", c->dt), n);
    if (key == S3K_GR) return done(snprintf(buf, n, "G,K,gr,%s", c->gr), n);
    if (key < 0 || key >= S3K_NUM_COUNT) return -1;
    return done(snprintf(buf, n, "G,K,%s,%ld", KEYS[key].name, (long)c->v[key]), n);
}
