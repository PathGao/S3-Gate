#include "motonav.h"
#ifdef ESP_PLATFORM
#include "sys.h"
#endif
#include <math.h>
#include <stdlib.h>
#include <string.h>

// 解析一个十进制整数字段 [s, end)。整段都得是数字（可带负号），否则失败。
static bool parse_int(const char *s, const char *end, int *out)
{
    if (s >= end || end - s > 10) return false;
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

// *q 指着逗号：读逗号后面到下一个逗号（或 end）的整数，*q 移到下一个逗号或 end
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

static bool starts(const char *s, size_t len, const char *pre)
{
    size_t n = strlen(pre);
    return len >= n && memcmp(s, pre, n) == 0;
}

static bool equals(const char *s, size_t len, const char *str)
{
    return len == strlen(str) && memcmp(s, str, len) == 0;
}

#ifdef ESP_PLATFORM
static void apply_clock(const char *s, const char *end)
{
    const char *comma = memchr(s, ',', end - s);
    if (!comma || comma == s || comma - s > 10) return;
    int64_t utc = 0;
    for (; s < comma; s++) {
        if (*s < '0' || *s > '9') return;
        utc = utc * 10 + (*s - '0');
    }
    // PCF85063 只有两位年份，sys.c 按 2000–2099 解码。
    if (utc < 946684800LL || utc >= 4102444800LL) return;
    int tz_min;
    if (parse_int(comma + 1, end, &tz_min) && tz_min >= -14 * 60 && tz_min <= 14 * 60)
        sys_set_clock(utc, tz_min);
}
#endif

static bool parse_dir(const char *s, size_t n, char *dir)
{
    if (n == 1 && strchr("LRUSA", s[0])) {
        *dir = s[0];
        return true;
    }
    if (n == 2 && s[0] == 'S' && (s[1] == 'L' || s[1] == 'R')) {
        *dir = s[1] == 'L' ? 'l' : 'r';
        return true;
    }
    return false;
}

// "方向,距离[,角度]"
static void parse_nav(const char *s, const char *end, mn_msg_t *m)
{
    const char *c1 = memchr(s, ',', end - s);
    if (!c1 || !parse_dir(s, c1 - s, &m->dir)) return;
    const char *d = c1 + 1;
    const char *c2 = memchr(d, ',', end - d);
    if (!parse_int(d, c2 ? c2 : end, &m->dist_m) || m->dist_m < 0) return;
    int a;
    if (c2 && !parse_int(c2 + 1, end, &a)) return;
    m->kind = MN_NAV;
    if (!c2) return;
    // 掉头带角度（S3 扩展）：正 = 右掉头，记成 180；负 = 左掉头，记成 -180。原版只有左掉头，不认角度
    if (m->dir == 'U') {
        if (a != 0) {
            m->has_angle = true;
            m->angle = a > 0 ? 180 : -180;
        }
        return;
    }
    // 角度只在符号和方向一致时采用（左负右正），否则让界面用默认角
    bool left = m->dir == 'L' || m->dir == 'l';
    bool right = m->dir == 'R' || m->dir == 'r';
    if ((left && a < 0) || (right && a > 0)) {
        if (a > 150) a = 150;
        if (a < -150) a = -150;
        m->has_angle = true;
        m->angle = a;
    }
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0xF;
}

// "#W,图标,温度,HH:MM,H|D,N,{4 个数}..."
static bool parse_weather(const char *q, const char *end, mn_weather_t *w)
{
    int v;
    if (!next_int(&q, end, &v) || v < 0 || v > 11) return false;
    w->icon = v;
    if (!next_int(&q, end, &v)) return false;
    w->temp = v;
    // 时间原样存（最多 7 字符）
    if (q >= end || *q != ',') return false;
    const char *t = q + 1, *te = memchr(t, ',', end - t);
    if (!te) return false;
    size_t tl = te - t < 7 ? te - t : 7;
    memcpy(w->time, t, tl);
    w->time[tl] = 0;
    q = te;
    if (end - q < 3 || (q[1] != 'H' && q[1] != 'D') || (q[2] != ',')) return false;
    w->hourly = q[1] == 'H';
    q += 2;
    int n;
    if (!next_int(&q, end, &n) || n < 0) return false;
    int max = w->hourly ? 6 : 4;
    if (n > max) n = max;
    w->n = 0;
    for (int i = 0; i < n; i++) {
        int f[4];
        for (int k = 0; k < 4; k++)
            if (!next_int(&q, end, &f[k])) return true;  // 组不全：只要前面完整的
        for (int k = 0; k < 4; k++) w->f[i][k] = f[k];
        w->n = i + 1;
    }
    return true;
}

// "#WX,AQI,预警数,预警级别,雨量格数,预警标题哈希,雨量..."
static bool parse_wx(const char *q, const char *end, mn_wx_t *x)
{
    int v[5];
    for (int k = 0; k < 5; k++)
        if (!next_int(&q, end, &v[k])) return false;
    if (v[3] < 0 || v[3] > MN_RAIN_MAX) return false;
    x->aqi = v[0];
    x->alerts = v[1];
    x->level = v[2];
    x->rain_n = v[3];
    x->alert_tag = (uint32_t)v[4];
    for (int i = 0; i < x->rain_n; i++) {
        int r;
        if (!next_int(&q, end, &r)) return false;  // 雨量格数对不上：整条不要
        x->rain[i] = r;
    }
    return true;
}

void motonav_parse_text(const uint8_t *p, size_t n, mn_msg_t *out)
{
    memset(out, 0, sizeof(*out));
    out->kind = MN_IGNORE;
    if (n > 511) n = 511;  // 截到 511 字节
    const char *s = (const char *)p, *end = s + n;
    while (s < end && (unsigned char)*s <= ' ') s++;
    while (end > s && (unsigned char)end[-1] <= ' ') end--;
    size_t len = end - s;
    if (len == 0) return;

    if (len == 1 && s[0] == 'C') {
        out->kind = MN_CLEAR;
        return;
    }
    if (s[0] != '#') {
        parse_nav(s, end, out);
        return;
    }

#ifdef ESP_PLATFORM
    if (starts(s, len, "#TM,")) {
        apply_clock(s + 4, end);
        return;
    }
#endif

    const char *q;
    int v;
    // 精确匹配和长前缀放在同字母短前缀前面（#WXRESET > #WX, > #W,，#ZACK, > #Z,）
    if (equals(s, len, "#WXRESET")) {
        out->kind = MN_WX_RESET;
    } else if (starts(s, len, "#WX,")) {
        if (parse_wx(s + 3, end, &out->wx)) out->kind = MN_WX;
    } else if (starts(s, len, "#W,")) {
        if (parse_weather(s + 2, end, &out->weather)) out->kind = MN_WEATHER;
    } else if (starts(s, len, "#ZACK,")) {
        q = s + 5;
        if (next_int(&q, end, &v) && q == end) {
            out->ack = v < 0 ? 0 : v > 5 ? 5 : v;
            out->kind = MN_MUSIC_ACK;
        }
    } else if (starts(s, len, "#Z,")) {
        int h, pl, a;
        q = s + 2;
        if (next_int(&q, end, &h) && next_int(&q, end, &pl) && next_int(&q, end, &a)) {
            out->music_have = h != 0;
            out->music_playing = pl != 0;
            out->music_actions = a & 7;
            out->kind = MN_MUSIC;
        }
    } else if (equals(s, len, "#M1") || equals(s, len, "#M0")) {
        out->on = s[2] == '1';
        out->kind = MN_PROG;
    } else if (starts(s, len, "#v,")) {
        if (parse_int(s + 3, end, &out->speed_kmh) && out->speed_kmh >= 0) out->kind = MN_SPEED;
    } else if (starts(s, len, "#p,")) {
        q = s + 2;
        if (next_int(&q, end, &out->frame) && next_int(&q, end, &out->x_dm) && next_int(&q, end, &out->y_dm) &&
            next_int(&q, end, &out->hdg) && next_int(&q, end, &out->speed_kmh) && q == end && out->speed_kmh >= 0)
            out->kind = MN_POS;
    } else if (starts(s, len, "#k")) {
        q = s + 2;
        out->kind = MN_LIMIT;  // 只有 #k 或格式不对 = 收起
        int a, b;
        if (next_int(&q, end, &a) && next_int(&q, end, &b) && q == end && a > 0) {
            out->limit = a;
            out->limit_dist = b;
        }
    } else if (starts(s, len, "#j")) {
        out->kind = MN_LANES;
        if (len > 3 && s[2] == ',') {
            int nl = (int)(len - 3) / 2;
            if (nl > MN_LANES_MAX) nl = MN_LANES_MAX;
            for (int i = 0; i < nl; i++) {
                out->lanes.bg[i] = hexval(s[3 + 2 * i]);
                out->lanes.fr[i] = hexval(s[4 + 2 * i]);
            }
            out->lanes.n = nl;
        }
    } else if (starts(s, len, "#e")) {
        out->kind = MN_TRIP;
        q = s + 2;
        if (next_int(&q, end, &out->remain_m) && next_int(&q, end, &out->eta_hhmm) &&
            next_int(&q, end, &out->lights) && q == end && out->remain_m >= 0)
            out->trip_ok = true;
    } else if (starts(s, len, "#g")) {
        out->kind = MN_LIGHT;
        q = s + 2;
        out->light_m = next_int(&q, end, &v) && v >= 0 ? v : -1;
    } else if (starts(s, len, "#y,")) {
        q = s + 2;
        if (next_int(&q, end, &v)) {
            out->on = v != 0;
            out->kind = MN_REROUTE;
        }
    } else if (starts(s, len, "#h")) {
        out->kind = MN_FASTER;
        q = s + 2;
        out->faster_min = next_int(&q, end, &v) && v >= 0 ? v : -1;
    } else if (starts(s, len, "#x,")) {
        q = s + 2;
        if (next_int(&q, end, &v)) {
            out->on = v != 0;
            out->kind = MN_GPS_WEAK;
        }
    } else if (starts(s, len, "#u")) {
        out->kind = MN_TRAFFIC;
        q = s + 2;
        while (out->traf.n < MN_TRAF_MAX) {
            int a, b, st;
            if (!next_int(&q, end, &a) || !next_int(&q, end, &b) || !next_int(&q, end, &st)) break;
            out->traf.seg[out->traf.n].a = a;
            out->traf.seg[out->traf.n].b = b;
            out->traf.seg[out->traf.n].st = st;
            out->traf.n++;
        }
    } else if (starts(s, len, "#c")) {
        out->kind = MN_CAMS;
        q = s + 2;
        if (next_int(&q, end, &out->cams.frame)) {
            while (out->cams.n < MN_CAMS_MAX) {
                int x, y, lim, icon;
                if (!next_int(&q, end, &x) || !next_int(&q, end, &y) || !next_int(&q, end, &lim) ||
                    !next_int(&q, end, &icon))
                    break;
                out->cams.cam[out->cams.n].x = x;
                out->cams.cam[out->cams.n].y = y;
                out->cams.cam[out->cams.n].limit = lim;
                out->cams.cam[out->cams.n].icon = icon < 0 || icon > 25 ? 0 : icon;
                out->cams.n++;
            }
        }
    } else if (starts(s, len, "#O")) {
        // "#O米/分钟[/最高车速]"
        const char *a = s + 2, *s1 = memchr(a, '/', end - a);
        if (!s1) return;
        const char *s2 = memchr(s1 + 1, '/', end - s1 - 1);
        out->stat_max_kmh = -1;
        if (!parse_int(a, s1, &out->stat_m) || !parse_int(s1 + 1, s2 ? s2 : end, &out->stat_min)) return;
        if (s2 && !parse_int(s2 + 1, end, &out->stat_max_kmh)) return;
        out->kind = MN_STATS;
    } else if (equals(s, len, "#J")) {
        out->kind = MN_WAYPOINT;
    } else if (equals(s, len, "#o")) {
        out->kind = MN_GHOST_OFF;
    } else if (starts(s, len, "#b,")) {
        q = s + 2;
        if (next_int(&q, end, &v) && q == end) {
            out->bright = v < 5 ? 5 : v > 255 ? 255 : v;   // 夹到 5–255
            out->kind = MN_BRIGHT;
        }
    } else if (starts(s, len, "#w,") || starts(s, len, "#Q,") || starts(s, len, "#z,")) {
        // 要求整段是数字，不是数字的整条忽略
        q = s + 2;
        if (next_int(&q, end, &v) && q == end) {
            out->on = v != 0;
            out->kind = s[1] == 'w' ? MN_CLEAN : s[1] == 'Q' ? MN_CURVE : MN_CRUISE;
        }
    } else if (equals(s, len, "#n,1") || equals(s, len, "#n,0")) {
        out->on = s[3] == '1';
        out->kind = MN_NIGHT;
    } else if (starts(s, len, "#i,")) {
        if (len < 4) return;
        out->kind = MN_CALL;
        out->on = s[3] == '1';
        if (out->on && len > 5 && s[4] == ',') {
            size_t nl = len - 5 > 16 ? 16 : len - 5;
            memcpy(out->call_num, s + 5, nl);
            out->call_num[nl] = 0;
        }
    }
    // 其他 # 指令一律忽略
}

// ================= 'M' 大块数据 =================

static uint16_t rd16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return rd16(p) | (uint32_t)rd16(p + 2) << 16; }

// 要存内容的类型和缓冲上限（协议 2.15 的表）
static uint32_t bulk_keep(const mn_bulk_t *b, uint8_t t)
{
    if (!b->alloc) return 0;
    return t == 2 ? MN_ROUTE_MAX_BYTES : t == 4 ? MN_GHOST_MAX_BYTES : t == 3 ? MN_RASTER_MAX_BYTES : t == 5 ? MAPFC_MAX_BYTES : 0;
}

static void slot_clear(mn_bulk_t *b, mn_bulk_slot_t *s)
{
    if (s->data && b->free) b->free(s->data);
    memset(s, 0, sizeof(*s));
}

void motonav_bulk_reset(mn_bulk_t *b)
{
    for (int i = 0; i < MN_BULK_TYPES; i++) slot_clear(b, &b->slot[i]);
}

bool motonav_bulk_feed(mn_bulk_t *b, const uint8_t *p, size_t n, uint8_t *type, uint8_t *id)
{
    // 头 15 字节：'M' type id parts(u16) seq(u16) total(u32) offset(u32)
    if (n < 15 || p[0] != 'M') return false;
    uint8_t t = p[1];
    uint16_t parts = rd16(p + 3), seq = rd16(p + 5);
    uint32_t total = rd32(p + 7), off = rd32(p + 11);
    if (t < 1 || t > MN_BULK_TYPES || total == 0 || parts == 0 || parts > MN_BULK_MAX_PARTS || seq >= parts)
        return false;
    uint32_t keep = bulk_keep(b, t);
    if (keep && total > keep) return false;   // 超过该类型缓冲：丢弃

    mn_bulk_slot_t *s = &b->slot[t - 1];
    if (s->id != p[2] || s->total != total || s->parts != parts) {
        slot_clear(b, s);
        s->id = p[2];
        s->total = total;
        s->parts = parts;
    }
    uint8_t bit = 1u << (seq & 7);
    if (!(s->bits[seq >> 3] & bit)) {
        if (keep) {
            size_t len = n - 15;
            if (off > total || len > total - off) return false;   // 越界的片不要
            if (!s->data && !s->done) {
                s->data = b->alloc(total);
                if (!s->data) {   // 没内存：这一片当没收到，下一片再试
                    memset(s, 0, sizeof(*s));
                    return false;
                }
            }
            if (s->data) memcpy(s->data + off, p + 15, len);
        }
        s->bits[seq >> 3] |= bit;
        s->got++;
    }
    if (s->got < s->parts) return false;
    if (!s->done) s->done = 1;
    *type = t;
    *id = s->id;
    return true;
}

uint8_t *motonav_bulk_take(mn_bulk_t *b, uint8_t type, size_t *len)
{
    if (type < 1 || type > MN_BULK_TYPES) return NULL;
    mn_bulk_slot_t *s = &b->slot[type - 1];
    if (s->done != 1 || !s->data) {
        if (s->done == 1) s->done = 2;
        return NULL;
    }
    uint8_t *d = s->data;
    s->data = NULL;
    s->done = 2;
    *len = s->total;
    return d;
}

void motonav_bulk_drop(mn_bulk_t *b, uint8_t type)
{
    if (type >= 1 && type <= MN_BULK_TYPES) slot_clear(b, &b->slot[type - 1]);
}

// ================= 底图、路线 =================

bool motonav_raster_head(const uint8_t *p, size_t n, mn_raster_t *r)
{
    // u16 坐标系 | i32 x0 | i32 y0 | u16 w | u16 h | u16 flags [| 16×u16 调色板] | RLE
    if (n < 16) return false;
    uint16_t flags = rd16(p + 14);
    if (flags & 0x8000) return false;   // 调色板（卫星图）：S3-Gate 只画四类，不认
    r->frame = rd16(p);
    r->x0 = (int32_t)rd32(p + 2);
    r->y0 = (int32_t)rd32(p + 6);
    r->w = rd16(p + 10);
    r->h = rd16(p + 12);
    r->mpp_mm = flags & 0x3FFF;
    r->bld = (flags & 0x4000) != 0;
    r->rle = p + 16;
    r->rle_n = n - 16;
    return r->w && r->h && r->w <= MN_RASTER_MAX_PX && r->h <= MN_RASTER_MAX_PX && r->mpp_mm;
}

bool motonav_raster_decode(const mn_raster_t *r, uint8_t *out)
{
    const uint32_t need = (uint32_t)r->w * r->h;
    const uint8_t maxc = r->bld ? 7 : 3;
    const uint8_t *q = r->rle, *end = r->rle + r->rle_n;
    if (out) memset(out, 0, motonav_raster_bytes(r));
    uint32_t got = 0;
    int x = 0, y = 0;
    while (got < need) {
        if (q >= end) return false;          // 像素不够
        uint8_t b = *q++, c = b & 0x0F;
        uint32_t run = (b >> 4) + 1;
        if (run == 16) {
            if (q >= end) return false;
            run = 16 + *q++;
        }
        if (c > maxc) return false;          // 颜色越界
        if (run > need - got) return false;  // 行程溢出
        got += run;
        if (c > 3) c = 0;                    // 楼块的屋顶、轮廓并进街区
        if (!out) continue;
        while (run) {                        // 按行铺，可能跨行
            uint32_t k = (uint32_t)(r->w - x) < run ? (uint32_t)(r->w - x) : run;
            if (c) {
                // 分块存（motonav_raster_off）：一行里按 16 像素的块切开，每块算一次这一行的起点
                for (uint32_t i = 0; i < k;) {
                    uint8_t *q = out + motonav_raster_off(r->w, r->h, x & ~15, y);
                    uint32_t m = 16 - (uint32_t)(x & 15);   // 这一块里还剩几个像素
                    if (m > k - i) m = k - i;
                    for (uint32_t j = 0; j < m; j++, x++) q[(x & 15) >> 2] |= c << ((x & 3) * 2);
                    i += m;
                }
            } else {
                x += k;
            }
            run -= k;
            if (x == r->w) {
                x = 0;
                y++;
            }
        }
    }
    // 像素流后面只允许旧的 VCE 扩展（不实现，忽略）
    return q == end || (end - q >= 3 && q[0] == 'V' && q[1] == 'C' && q[2] == 'E');
}

bool motonav_route_parse(const uint8_t *p, size_t n, mn_route_t *r)
{
    // u16 坐标系 | i32 x | i32 y | u16 点数 | (点数-1)×{i16,i16} [| u16 红绿灯数 | 数×11 字节]
    if (n < 12) return false;
    r->frame = rd16(p);
    r->x0 = (int32_t)rd32(p + 2);
    r->y0 = (int32_t)rd32(p + 6);
    r->n = rd16(p + 10);
    if (r->n < 1 || r->n > MN_ROUTE_MAX_PTS) return false;
    size_t pts = 12 + (size_t)(r->n - 1) * 4;
    if (n < pts) return false;
    r->d = p + 12;
    r->curv = NULL;
    r->lights = 0;
    r->ld = p + n;
    if (n == pts) return true;
    if (n - pts < 2) return false;
    r->lights = rd16(p + pts);
    r->ld = p + pts + 2;
    return r->lights <= MN_ROUTE_LIGHT_MAX && n - pts - 2 == (size_t)r->lights * 11;
}

bool motonav_map_build(mn_map_t *part, uint8_t type, const uint8_t *p, size_t n, void *(*alloc)(size_t))
{
    if (type == 3) {
        mn_raster_t r;
        if (!motonav_raster_head(p, n, &r) || !motonav_raster_decode(&r, NULL)) return false;
        uint8_t *px = alloc(motonav_raster_bytes(&r));
        if (!px) return false;
        motonav_raster_decode(&r, px);
        r.rle = NULL;
        r.rle_n = 0;
        part->r = r;
        part->px = px;
        part->have = true;
        return true;
    }
    if (type == 2) {
        mn_route_t rt;
        if (!motonav_route_parse(p, n, &rt)) return false;
        uint8_t *buf = alloc(n + rt.n);   // 后面接每点弯急，一块申请一块放
        if (!buf) return false;
        memcpy(buf, p, n);
        motonav_route_parse(buf, n, &rt);   // 指针改指到自己的副本
        motonav_route_curv(&rt, buf + n);
        rt.curv = buf + n;
        part->route = rt;
        part->route_buf = buf;
        part->have_route = true;
        return true;
    }
    if (type == 4) {
        // 协议 2.15：2 ≤ n ≤ 6000、长度够 12 + 4×(n−1)，不合格不回 K；后面多出来的字节不看
        if (n < 12 || rd16(p + 10) < 2 || rd16(p + 10) > MN_GHOST_MAX_PTS) return false;
        size_t pts = 12 + (size_t)(rd16(p + 10) - 1) * 4;
        mn_route_t rt;
        if (n < pts || !motonav_route_parse(p, pts, &rt) || rt.n < 2) return false;
        uint8_t *buf = alloc(pts);
        if (!buf) return false;
        memcpy(buf, p, pts);
        motonav_route_parse(buf, pts, &rt);
        part->ghost = rt;
        part->ghost_buf = buf;
        part->have_ghost = true;
        return true;
    }
    return false;
}

void motonav_map_swap(mn_map_t *m, mn_map_t *part, uint8_t type)
{
    if (type == 3) {
        mn_raster_t r = m->r;
        uint8_t *px = m->px;
        bool have = m->have;
        m->r = part->r;
        m->px = part->px;
        m->have = part->have;
        part->r = r;
        part->px = px;
        part->have = have;
    } else if (type == 2) {
        mn_route_t rt = m->route;
        uint8_t *buf = m->route_buf;
        bool have = m->have_route;
        m->route = part->route;
        m->route_buf = part->route_buf;
        m->have_route = part->have_route;
        part->route = rt;
        part->route_buf = buf;
        part->have_route = have;
    } else if (type == 4) {
        mn_route_t rt = m->ghost;
        uint8_t *buf = m->ghost_buf;
        bool have = m->have_ghost;
        m->ghost = part->ghost;
        m->ghost_buf = part->ghost_buf;
        m->have_ghost = part->have_ghost;
        part->ghost = rt;
        part->ghost_buf = buf;
        part->have_ghost = have;
    } else {
        return;
    }
    m->seq++;
}

void motonav_map_free(mn_map_t *m, void (*fr)(void *))
{
    if (m->px) fr(m->px);
    if (m->route_buf) fr(m->route_buf);
    if (m->ghost_buf) fr(m->ghost_buf);
    m->px = NULL;
    m->route_buf = NULL;
    m->ghost_buf = NULL;
    m->have = m->have_route = m->have_ghost = false;
}

// ---- 弯道急缓（G8）：三个游标（后窗、当前点、前窗）都只往前走，O(n) ----
typedef struct {
    const mn_route_t *r;
    int i;                    // 在第几个点
    float x, y, cum;          // 这个点、离路线起点的路程
} rcur_t;

static void rc_init(rcur_t *c, const mn_route_t *r)
{
    c->r = r;
    c->i = 0;
    c->x = (float)r->x0;
    c->y = (float)r->y0;
    c->cum = 0;
}

// 下一个点（不动游标）
static void rc_peek(const rcur_t *c, float *x, float *y)
{
    const uint8_t *q = c->r->d + (size_t)c->i * 4;
    *x = c->x + (int16_t)(q[0] | q[1] << 8);
    *y = c->y + (int16_t)(q[2] | q[3] << 8);
}

static void rc_step(rcur_t *c)
{
    float nx, ny;
    rc_peek(c, &nx, &ny);
    c->cum += hypotf(nx - c->x, ny - c->y);
    c->x = nx;
    c->y = ny;
    c->i++;
}

void motonav_route_curv(const mn_route_t *r, uint8_t *out)
{
    const float H = MN_CURV_HALF_M;
    rcur_t b, p, a;
    rc_init(&b, r);
    rc_init(&p, r);
    rc_init(&a, r);
    float apx = a.x, apy = a.y, apc = 0;   // 前窗游标的上一个点
    for (int i = 0; i < r->n; i++) {
        if (i) rc_step(&p);
        // 后窗：b 停在「离当前点还有 ≥ H 米」的最后一个点
        for (;;) {
            if (b.i >= p.i) break;
            float nx, ny;
            rc_peek(&b, &nx, &ny);
            if (b.cum + hypotf(nx - b.x, ny - b.y) > p.cum - H) break;
            rc_step(&b);
        }
        float bx = b.x, by = b.y, lb = p.cum - b.cum;
        if (lb > H && b.i < p.i) {   // 在 b 到下一点之间插到正好 H 米处
            float nx, ny;
            rc_peek(&b, &nx, &ny);
            float sl = hypotf(nx - b.x, ny - b.y), t = sl > 0 ? (p.cum - H - b.cum) / sl : 0;
            bx = b.x + (nx - b.x) * t;
            by = b.y + (ny - b.y) * t;
            lb = H;
        }
        // 前窗：a 走到离当前点 ≥ H 米的第一个点（或路线尾）
        if (a.i < p.i) {
            a = p;
            apx = p.x;
            apy = p.y;
            apc = p.cum;
        }
        while (a.i < r->n - 1 && a.cum < p.cum + H) {
            apx = a.x;
            apy = a.y;
            apc = a.cum;
            rc_step(&a);
        }
        float fx = a.x, fy = a.y, lf = a.cum - p.cum;
        if (lf > H && a.i > p.i) {
            float sl = a.cum - apc, t = sl > 0 ? (p.cum + H - apc) / sl : 0;
            fx = apx + (a.x - apx) * t;
            fy = apy + (a.y - apy) * t;
            lf = H;
        }
        uint8_t cls = MN_CURV_EASY;
        if (lb >= 3.0f && lf >= 3.0f) {
            float h0 = atan2f(p.x - bx, p.y - by), h1 = atan2f(fx - p.x, fy - p.y);
            float d = fabsf(h1 - h0) * 57.29578f;
            if (d > 180.0f) d = 360.0f - d;
            cls = d >= MN_CURV_SHARP_DEG ? MN_CURV_SHARP : d >= MN_CURV_MID_DEG ? MN_CURV_MID : MN_CURV_EASY;
        }
        out[i] = cls;
    }
}

// ================= 'B' 文字图片 =================

void motonav_img_clear(mn_img_t *im)
{
    im->w = 0;
    im->h = 0;
    im->recv_id = -1;
}

void motonav_img_reset(mn_img_t imgs[MN_IMG_SLOTS])
{
    for (int i = 0; i < MN_IMG_SLOTS; i++) motonav_img_clear(&imgs[i]);
}

int motonav_img_feed(mn_img_t imgs[MN_IMG_SLOTS], const uint8_t *p, size_t n)
{
    // 头 10 字节：'B' slot id part parts w(u16) h off(u16)
    if (n < 10 || p[0] != 'B') return -1;
    int slot = p[1], id = p[2], part = p[3], parts = p[4];
    int w = rd16(p + 5), h = p[7], off = rd16(p + 8);
    if (slot >= MN_IMG_SLOTS) return -1;
    mn_img_t *im = &imgs[slot];
    if (w == 0 || h == 0 || parts == 0) {  // 空图：清掉这一栏
        motonav_img_clear(im);
        return slot;
    }
    size_t total = motonav_img_bytes(w, h);
    if (total > MN_IMG_MAX || parts > MN_IMG_MAX_PARTS || part >= parts) return -1;
    if (id != im->recv_id || w != im->rw || h != im->rh || parts != im->rparts) {  // 新的一张：重新收
        im->recv_id = id;
        im->rw = w;
        im->rh = h;
        im->rparts = parts;
        im->rmask = 0;
    }
    size_t len = n - 10;
    if ((size_t)off >= total) len = 0;
    else if (off + len > total) len = total - off;
    if (len) memcpy(im->recv + off, p + 10, len);
    im->rmask |= 1UL << part;
    uint32_t full = parts >= 32 ? 0xFFFFFFFFUL : (1UL << parts) - 1;
    if ((im->rmask & full) != full) return -1;
    // 收齐：和显示缓冲对调
    uint8_t *t = im->show;
    im->show = im->recv;
    im->recv = t;
    im->w = im->rw;
    im->h = im->rh;
    im->recv_id = -1;
    return slot;
}

// ================= 行程进度 =================

void motonav_prog_reset(mn_prog_t *p)
{
    memset(p, 0, sizeof(*p));
    p->last_rm = -1;
}

void motonav_prog_feed(mn_prog_t *p, int remain_m, int64_t now_ms)
{
    if (p->last_rm < 0) {
        p->base_m = p->done_m;  // 第一条：路线从这里开始
    } else {
        long d = (long)p->last_rm - remain_m;
        long cap = 200 + (long)((now_ms - p->last_ms) / 1000) * 60;  // 最快按 60 米/秒算
        if (d > 0 && d <= cap) p->done_m += d;
        else if (d > cap || d < -50) p->base_m = p->done_m;  // 跳变 = 换了路线，路况从这里重新算
    }
    p->last_rm = remain_m;
    p->last_ms = now_ms;
}

int motonav_prog_permille(const mn_prog_t *p)
{
    if (p->last_rm < 0) return -1;
    long total = (long)p->done_m + p->last_rm;
    if (total < 300) return -1;  // 太短的路线不显示
    return (int)((long long)p->done_m * 1000 / total);
}

bool motonav_traf_span(const mn_prog_t *p, int32_t a, int32_t b, int *p0, int *p1)
{
    if (p->last_rm < 0 || b <= a) return false;
    long total = (long)p->done_m + p->last_rm;
    if (total <= 0) return false;
    long lo = (long)p->base_m + a, hi = (long)p->base_m + b;
    if (lo < p->done_m) lo = p->done_m;  // 已走过的不画
    if (hi > total) hi = total;
    if (hi <= lo) return false;
    *p0 = (int)(lo * 1000 / total);
    *p1 = (int)(hi * 1000 / total);
    return *p1 > *p0;
}

// ================= 电子眼 =================

int motonav_cam_ahead(const mn_cams_t *c, int frame, float x, float y, int hdg, int max_m, int *dist_m)
{
    int best = -1;
    float bd = (float)max_m;
    if (c->frame != frame) return -1;
    for (int i = 0; i < c->n; i++) {
        float dx = c->cam[i].x - x, dy = c->cam[i].y - y;  // x 向东、y 向北
        float d = sqrtf(dx * dx + dy * dy);
        if (d > bd) continue;
        if (d > 15) {  // 很近的不看方位（已经在旁边了）
            float brg = atan2f(dx, dy) * 57.29578f;  // 正北 0 顺时针
            float diff = fmodf(brg - hdg + 540.0f, 360.0f) - 180.0f;
            if (fabsf(diff) > 60) continue;
        }
        bd = d;
        best = i;
    }
    if (best >= 0) *dist_m = (int)lroundf(bd);
    return best;
}

// ================= 地图位置平滑（A9）=================

static float wrap180(float d)
{
    while (d > 180) d -= 360;
    while (d < -180) d += 360;
    return d;
}

void mn_pose_reset(mn_pose_t *p)
{
    memset(p, 0, sizeof *p);
    p->vt = -1;
}

// 最近一个定位往后推到 now 的位置和朝向：沿圆弧（转弯速度不变）推 min(经过时间, 1.5 s) + 0.3 s。
// 停着、不是连续行驶时不推
static void pose_pred(const mn_pose_t *p, int64_t now, float *x, float *y, float *h)
{
    *x = p->x;
    *y = p->y;
    *h = p->hdg;
    if (!p->live || p->v < MN_POSE_MIN_MPS) return;
    int64_t age = now - p->t;
    if (age < 0) age = 0;
    if (age > MN_POSE_MAX_EXTRAP_MS) age = MN_POSE_MAX_EXTRAP_MS;
    float tau = (age + MN_POSE_LEAD_MS) / 1000.0f;
    const float D = 3.14159265f / 180.0f;
    float th = p->hdg * D, w = p->rate * D;
    if (fabsf(p->rate) < 0.5f) {   // 基本直行
        *x += p->v * tau * sinf(th);
        *y += p->v * tau * cosf(th);
    } else {   // 朝向 θ(t) = θ0 + ωt（正北 0 顺时针），速度 (v sinθ, v cosθ) 积分
        float th1 = th + w * tau;
        *x += p->v / w * (cosf(th) - cosf(th1));
        *y += p->v / w * (sinf(th1) - sinf(th));
    }
    *h = p->hdg + p->rate * tau;
}

// 差值还剩几成：平滑阶梯，开始和结束都不突变
static float pose_blend(const mn_pose_t *p, int64_t now)
{
    float s = (now - p->t) / (float)MN_POSE_BLEND_MS;
    if (s >= 1) return 0;
    if (s <= 0) return 1;
    return 1 - s * s * (3 - 2 * s);
}

void mn_pose_fix(mn_pose_t *p, int64_t now, int frame, float x, float y, float hdg, float kmh)
{
    float v = kmh / 3.6f;
    if (!(v > 0)) v = 0;
    hdg = fmodf(hdg, 360);
    if (hdg < 0) hdg += 360;
    bool same = p->have && p->frame == frame && now >= p->t;    // 同一个坐标系里接着来的
    bool cont = same && now - p->t <= MN_POSE_GAP_MS;            // 而且没断：连续行驶，可以外推
    float sx = x, sy = y;
    if (same) {   // 画面现在在哪：旧的推算 + 旧差值剩下的
        float h;
        pose_pred(p, now, &sx, &sy, &h);
        float f = pose_blend(p, now);
        sx += p->cx * f;
        sy += p->cy * f;
    }
    float rate = 0;
    if (cont && now - p->t >= 200) {
        rate = wrap180(hdg - p->hdg) / ((now - p->t) / 1000.0f);
        if (rate > MN_POSE_TURN_MAX_DPS) rate = MN_POSE_TURN_MAX_DPS;
        if (rate < -MN_POSE_TURN_MAX_DPS) rate = -MN_POSE_TURN_MAX_DPS;
    }
    p->have = true;
    p->live = cont;
    p->frame = frame;
    p->x = x;
    p->y = y;
    p->hdg = hdg;
    p->v = v;
    p->rate = rate;
    p->t = now;
    p->cx = p->cy = 0;
    if (!same) {   // 第一个定位、换坐标系：直接显示，朝向也直接对上
        p->vt = -1;
        return;
    }
    float nx, ny, nh;
    pose_pred(p, now, &nx, &ny, &nh);
    float ex = sx - nx, ey = sy - ny;
    if (ex * ex + ey * ey > MN_POSE_SNAP_M * MN_POSE_SNAP_M) return;   // 差太远：跳过去
    p->cx = ex;
    p->cy = ey;
}

void mn_pose_get(mn_pose_t *p, int64_t now, float *x, float *y, float *hdg)
{
    float h;
    pose_pred(p, now, x, y, &h);
    float f = pose_blend(p, now);
    *x += p->cx * f;
    *y += p->cy * f;
    if (p->vt < 0) {
        p->vh = h;
    } else {
        float dt = (now - p->vt) / 1000.0f;
        if (dt < 0) dt = 0;
        if (dt > 0.25f) dt = 0.25f;   // 隔太久（切走又回来）别一下转太多
        float step = wrap180(h - p->vh) * (1 - expf(-dt / MN_POSE_HDG_TAU_S));
        float lim = MN_POSE_HDG_RATE_DPS * dt;   // 按时间限速，和帧率无关
        if (step > lim) step = lim;
        if (step < -lim) step = -lim;
        p->vh += step;
    }
    p->vt = now;
    p->vh = fmodf(p->vh, 360);
    if (p->vh < 0) p->vh += 360;
    *hdg = p->vh;
}

bool mn_pose_moving(const mn_pose_t *p, int64_t now)
{
    if (!p->have) return false;
    if (p->live && p->v >= MN_POSE_MIN_MPS && now - p->t < MN_POSE_MAX_EXTRAP_MS) return true;
    if ((p->cx != 0 || p->cy != 0) && now - p->t < MN_POSE_BLEND_MS) return true;
    float x, y, h;
    pose_pred(p, now, &x, &y, &h);
    return p->vt < 0 || fabsf(wrap180(h - p->vh)) > 0.05f;
}
