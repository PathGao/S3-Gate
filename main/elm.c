#include "elm.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

// ---------- 分帧 ----------

void elm_rx_reset(elm_rx_t *r)
{
    r->n = 0;
    r->over = false;
}

int elm_rx_feed(elm_rx_t *r, const uint8_t *p, size_t n, void (*on_frame)(const char *txt, void *ctx), void *ctx)
{
    int frames = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t c = p[i];
        if (c == 0) continue;   // 有的适配器在 '>' 前后夹 0x00
        if (c == '>') {
            if (r->over) {
                r->buf[0] = 0x7F;   // 超长：交出一个不可打印字符，判成乱码
                r->n = 1;
            }
            r->buf[r->n] = 0;
            on_frame(r->buf, ctx);
            frames++;
            elm_rx_reset(r);
            continue;
        }
        if (r->n >= ELM_FRAME_MAX - 1) {
            r->over = true;
            continue;
        }
        r->buf[r->n++] = (char)c;
    }
    return frames;
}

// ---------- 按行处理 ----------

// 取下一行（\r 或 \n 分隔），去掉首尾空格。返回行长，*next 指向下一行开头；没有行了返回 -1
static int next_line(const char **pp, char *line, int max)
{
    const char *p = *pp;
    while (*p == '\r' || *p == '\n') p++;
    if (!*p) return -1;
    const char *e = p;
    while (*e && *e != '\r' && *e != '\n') e++;
    *pp = e;
    while (p < e && *p == ' ') p++;
    while (e > p && e[-1] == ' ') e--;
    int n = (int)(e - p);
    if (n > max - 1) n = max - 1;
    memcpy(line, p, n);
    line[n] = 0;
    return n;
}

// 去掉行内空格（ATS1 时数据字节之间有空格），转大写
static int squeeze(const char *in, char *out, int max)
{
    int n = 0;
    for (; *in && n < max - 1; in++)
        if (*in != ' ') out[n++] = (char)toupper((unsigned char)*in);
    out[n] = 0;
    return n;
}

static bool all_hex(const char *s, int n)
{
    if (n == 0) return false;
    for (int i = 0; i < n; i++)
        if (!isxdigit((unsigned char)s[i])) return false;
    return true;
}

static bool printable(const char *s)
{
    for (; *s; s++)
        if ((unsigned char)*s < 0x20 || (unsigned char)*s > 0x7E) return false;
    return true;
}

// 多帧片段「0:4100BE3FA813」：返回冒号后的位置，不是片段返回 NULL
static const char *segment(const char *s, int *idx)
{
    if (isxdigit((unsigned char)s[0]) && s[1] == ':') {
        *idx = (int)strtol((char[]){s[0], 0}, NULL, 16);
        return s + 2;
    }
    return NULL;
}

elm_kind_t elm_classify(const char *txt)
{
    bool data = false, nodata = false, err = false, stopped = false, unk = false, ok = false, banner = false,
         garble = false, text = false;
    char line[ELM_FRAME_MAX], sq[ELM_FRAME_MAX];
    const char *p = txt;
    while (next_line(&p, line, sizeof line) >= 0) {
        if (!line[0]) continue;
        if (!printable(line)) {
            garble = true;
            continue;
        }
        int n = squeeze(line, sq, sizeof sq);
        if (strstr(sq, "ELM327")) banner = true;
        else if (!strncmp(sq, "SEARCHING", 9)) continue;
        else if (!strncmp(sq, "BUSINIT", 7)) err |= strstr(sq, "ERROR") != NULL;   // 「BUS INIT: ...OK」不算回包
        else if (!strcmp(sq, "NODATA")) nodata = true;
        else if (!strcmp(sq, "OK")) ok = true;
        else if (!strcmp(sq, "?")) unk = true;
        else if (!strcmp(sq, "STOPPED")) stopped = true;
        else if (strstr(sq, "UNABLETOCONNECT") || strstr(sq, "ERROR") || strstr(sq, "BUFFERFULL") ||
                 strstr(sq, "BUSBUSY") || strstr(sq, "LVRESET") || strstr(sq, "ACTALERT") || !strcmp(sq, "ERR"))
            err = true;
        else {
            int idx;
            const char *seg = segment(sq, &idx);
            const char *h = seg ? seg : sq;
            int hn = n - (int)(h - sq);
            if (all_hex(h, hn) && (seg || (hn >= 4 && hn % 2 == 0))) data = true;
            else if (all_hex(h, hn) && hn % 2 == 1 && hn > 3) garble = true;   // 半截数据
            else text = true;
        }
    }
    if (banner) return ELM_R_BANNER;
    if (data) return ELM_R_DATA;
    if (err) return ELM_R_ERROR;
    if (nodata) return ELM_R_NODATA;
    if (stopped) return ELM_R_STOPPED;
    if (unk) return ELM_R_UNKNOWN;
    if (ok) return ELM_R_OK;
    if (garble) return ELM_R_GARBLE;
    if (text) return ELM_R_TEXT;
    return ELM_R_EMPTY;
}

// ---------- Mode 01 ----------

int elm_pid_len(uint8_t pid)
{
    switch (pid) {
    case 0x00: case 0x20: case 0x40: case 0x60: case 0x80: case 0xA0: case 0xC0:
    case 0x01: case 0xA4: case 0xA6:
        return 4;
    case 0x03: case 0x0C: case 0x10: case 0x1F: case 0x21: case 0x31: case 0x42: case 0x43: case 0x5E:
        return 2;
    case 0x04: case 0x05: case 0x06: case 0x07: case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0D:
    case 0x0E: case 0x0F: case 0x11: case 0x2F: case 0x33: case 0x45: case 0x46: case 0x49: case 0x4A:
    case 0x4C: case 0x51: case 0x5B: case 0x5C:
        return 1;
    default:
        return 0;
    }
}

static bool is_bitmap(uint8_t pid) { return pid % 0x20 == 0 && pid <= 0xC0; }

static void store(elm_val_t *out, int *cnt, int max, uint8_t pid, const uint8_t *d, int len)
{
    for (int i = 0; i < *cnt; i++) {
        if (out[i].pid != pid) continue;
        if (is_bitmap(pid))
            for (int k = 0; k < len; k++) out[i].d[k] |= d[k];
        return;   // 几个电脑都答了：取第一个
    }
    if (*cnt >= max) return;
    elm_val_t *v = &out[(*cnt)++];
    v->pid = pid;
    v->n = (uint8_t)len;
    memcpy(v->d, d, len);
}

static void message(const uint8_t *b, int n, elm_val_t *out, int *cnt, int max)
{
    if (n < 2 || b[0] != 0x41) return;   // 7F 是否定回答，其他模式不管
    int i = 1;
    while (i < n) {
        uint8_t pid = b[i];
        int len = elm_pid_len(pid);
        if (!len || i + 1 + len > n) break;
        store(out, cnt, max, pid, b + i + 1, len);
        i += 1 + len;
    }
}

static int hex_bytes(const char *h, int hn, uint8_t *b, int max)
{
    int n = 0;
    for (int i = 0; i + 1 < hn && n < max; i += 2) {
        char t[3] = {h[i], h[i + 1], 0};
        b[n++] = (uint8_t)strtol(t, NULL, 16);
    }
    return n;
}

int elm_parse_01(const char *txt, elm_val_t *out, int max)
{
    int cnt = 0;
    char line[ELM_FRAME_MAX], sq[ELM_FRAME_MAX];
    uint8_t multi[128], b[64];
    int mn = 0, mtotal = -1;   // 正在拼的多帧报文、首行声明的字节数
    const char *p = txt;
    while (next_line(&p, line, sizeof line) >= 0) {
        if (!printable(line)) continue;
        int n = squeeze(line, sq, sizeof sq);
        int idx;
        const char *seg = segment(sq, &idx);
        if (seg) {
            int hn = n - 2;
            if (!all_hex(seg, hn) || hn % 2) continue;
            if (idx == 0 && mn) {   // 新报文开始：先交出上一条
                message(multi, mtotal > 0 && mtotal < mn ? mtotal : mn, out, &cnt, max);
                mn = 0;
            }
            mn += hex_bytes(seg, hn, multi + mn, (int)sizeof multi - mn);
            continue;
        }
        if (n <= 3 && all_hex(sq, n)) {   // 多帧首行：字节数
            if (mn) message(multi, mtotal > 0 && mtotal < mn ? mtotal : mn, out, &cnt, max);
            mn = 0;
            mtotal = (int)strtol(sq, NULL, 16);
            continue;
        }
        if (n < 4 || n % 2 || !all_hex(sq, n)) continue;   // 乱码、半截、文字行
        int bn = hex_bytes(sq, n, b, sizeof b);
        message(b, bn, out, &cnt, max);
    }
    if (mn) message(multi, mtotal > 0 && mtotal < mn ? mtotal : mn, out, &cnt, max);
    return cnt;
}

bool elm_parse_volt(const char *txt, float *v)
{
    char line[64];
    const char *p = txt;
    while (next_line(&p, line, sizeof line) >= 0) {
        char *end;
        float f = strtof(line, &end);
        if (end != line && (*end == 'V' || *end == 'v') && f > 0 && f < 40) {
            *v = f;
            return true;
        }
    }
    return false;
}

int elm_parse_proto(const char *txt)
{
    char line[64];
    const char *p = txt;
    while (next_line(&p, line, sizeof line) >= 0) {
        const char *s = line;
        if ((s[0] == 'A' || s[0] == 'a') && s[1] && !s[2]) s++;
        if (s[0] && !s[1] && isxdigit((unsigned char)s[0])) {
            int v = (int)strtol(s, NULL, 16);
            if (v >= 1 && v <= 12) return v;
        }
    }
    return 0;
}

bool elm_pid_supported(const uint32_t bm[ELM_BM_N], uint8_t pid)
{
    if (pid == 0) return false;
    int k = (pid - 1) / 32;
    if (k >= ELM_BM_N) return false;
    return bm[k] >> (31 - (pid - 1) % 32) & 1;
}

char elm_gear_a4(const uint8_t *d)
{
    if (!(d[0] & 0x02)) return 0;
    int g = d[1] >> 4;
    return g >= 1 && g <= 9 ? (char)('0' + g) : 0;
}
