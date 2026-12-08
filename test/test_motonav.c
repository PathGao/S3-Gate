// 主机上跑：cc -I main test/test_motonav.c main/motonav.c -lm -o /tmp/t && /tmp/t
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "motonav.h"

static mn_msg_t parse(const char *s)
{
    mn_msg_t m;
    motonav_parse_text((const uint8_t *)s, strlen(s), &m);
    return m;
}

// 拼一个 'M' 分片头（不带数据）
static size_t mk_bulk(uint8_t *p, int type, int id, int parts, int seq, unsigned total)
{
    p[0] = 'M'; p[1] = type; p[2] = id;
    p[3] = parts & 0xFF; p[4] = parts >> 8;
    p[5] = seq & 0xFF; p[6] = seq >> 8;
    for (int i = 0; i < 4; i++) p[7 + i] = total >> (8 * i);
    memset(p + 11, 0, 4);
    return 15;
}

// ---- 'M' 存内容：type 2/3 按 offset 拷进缓冲，收齐取走；不合格清掉从头收 ----
static int s_allocs;
static void *t_alloc(size_t n) { s_allocs++; return malloc(n); }
static void t_free(void *p) { s_allocs--; free(p); }

// 一片：头 15 字节 + data[off, off+len)
static size_t mk_frag(uint8_t *p, int type, int id, int parts, int seq, const uint8_t *data, unsigned total, unsigned off,
                      unsigned len)
{
    mk_bulk(p, type, id, parts, seq, total);
    for (int i = 0; i < 4; i++) p[11 + i] = off >> (8 * i);
    memcpy(p + 15, data + off, len);
    return 15 + len;
}

static void put16(uint8_t *p, int v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; }
static void put32(uint8_t *p, int32_t v) { for (int i = 0; i < 4; i++) p[i] = ((uint32_t)v >> (8 * i)) & 0xFF; }

// type 3 头：坐标系 7、左上角 (-100, 50)、w×h、每像素 2000 mm
static size_t raster_head(uint8_t *p, int w, int h, int flags)
{
    put16(p, 7); put32(p + 2, -100); put32(p + 6, 50); put16(p + 10, w); put16(p + 12, h); put16(p + 14, flags);
    return 16;
}

static void test_raster(void)
{
    // 5×3：第 0 行 0 1 1 1 2，第 1 行 2 2 2 3 3，第 2 行 0×5（跨行的行程）
    uint8_t p[64];
    size_t n = raster_head(p, 5, 3, 2000);
    p[n++] = 0x00;           // 1 个 0
    p[n++] = 0x21;           // 3 个 1
    p[n++] = 0x32;           // 4 个 2（跨到第 1 行）
    p[n++] = 0x13;           // 2 个 3
    p[n++] = 0x40;           // 5 个 0
    mn_raster_t r;
    assert(motonav_raster_head(p, n, &r));
    assert(r.frame == 7 && r.x0 == -100 && r.y0 == 50 && r.w == 5 && r.h == 3 && r.mpp_mm == 2000 && !r.bld);
    uint8_t px[6];
    assert(motonav_raster_bytes(&r) == 6 && motonav_raster_stride(5) == 2);
    assert(motonav_raster_decode(&r, px));
    static const uint8_t want[3][5] = {{0, 1, 1, 1, 2}, {2, 2, 2, 3, 3}, {0, 0, 0, 0, 0}};
    for (int y = 0; y < 3; y++)
        for (int x = 0; x < 5; x++) assert(motonav_raster_px(px, 5, 3, x, y) == want[y][x]);

    // 长行程：r = 15 再读一个字节，16 + k 个
    uint8_t q[32];
    size_t m = raster_head(q, 300, 1, 1000);
    q[m++] = 0xF1; q[m++] = 255;   // 271 个 1
    q[m++] = 0xF3; q[m++] = 13;    // 29 个 3
    assert(motonav_raster_head(q, m, &r) && motonav_raster_decode(&r, NULL));
    uint8_t row[75];
    assert(motonav_raster_decode(&r, row));
    assert(motonav_raster_px(row, 300, 1, 0, 0) == 1 && motonav_raster_px(row, 300, 1, 270, 0) == 1 &&
           motonav_raster_px(row, 300, 1, 271, 0) == 3 && motonav_raster_px(row, 300, 1, 299, 0) == 3);

    // 分块存（A3）：随机 RLE，宽高除不尽 16（最右一块窄、最下一条带矮），和按行铺的参照逐像素一样；
    // 字节数不变，每个像素的位置只用一次
    {
        static const int WH[][2] = {{37, 21}, {16, 16}, {1, 40}, {133, 3}, {301, 290}};
        static uint8_t rle[300000], ref[301 * 290];
        for (size_t t = 0; t < sizeof WH / sizeof WH[0]; t++) {
            int w = WH[t][0], h = WH[t][1];
            size_t k = raster_head(rle, w, h, 1000);
            uint32_t left = (uint32_t)w * h, pos = 0, seed = 12345u + (uint32_t)t;
            while (left) {
                seed = seed * 1103515245u + 12345u;
                uint32_t run = 1 + (seed >> 16) % 40, c = (seed >> 8) & 3;
                if (run > left) run = left;
                if (run >= 16) { rle[k++] = (uint8_t)(0xF0 | c); rle[k++] = (uint8_t)(run - 16); }
                else rle[k++] = (uint8_t)((run - 1) << 4 | c);
                for (uint32_t i = 0; i < run; i++) ref[pos++] = (uint8_t)c;
                left -= run;
            }
            assert(motonav_raster_head(rle, k, &r) && motonav_raster_decode(&r, NULL));
            size_t nb = motonav_raster_bytes(&r);
            uint8_t *out = malloc(nb), *used = calloc(nb * 4, 1);
            assert(motonav_raster_decode(&r, out));
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    size_t o = motonav_raster_off(w, h, x, y);
                    assert(o < nb && !used[o * 4 + (x & 3)]++);
                    assert(motonav_raster_px(out, w, h, x, y) == ref[(size_t)y * w + x]);
                }
            free(out);
            free(used);
        }
    }

    // 校验：像素少了、多了（行程溢出）、颜色越界、尾巴不是 VCE
    assert(motonav_raster_head(p, n - 1, &r) && !motonav_raster_decode(&r, NULL));
    p[n - 1] = 0x50;   // 6 个 0：溢出
    assert(motonav_raster_head(p, n, &r) && !motonav_raster_decode(&r, px));
    p[n - 1] = 0x44;   // 颜色 4，普通图不允许
    assert(motonav_raster_head(p, n, &r) && !motonav_raster_decode(&r, NULL));
    p[n - 1] = 0x40;
    p[n] = 'X';
    assert(motonav_raster_head(p, n + 1, &r) && !motonav_raster_decode(&r, NULL));
    memcpy(p + n, "VCE", 3);
    assert(motonav_raster_head(p, n + 3, &r) && motonav_raster_decode(&r, NULL));
    // 带楼块（bit14）：颜色 4–7 允许，画成街区 0
    raster_head(p, 5, 3, 0x4000 | 2000);
    p[20] = 0x45;
    assert(motonav_raster_head(p, n, &r) && r.bld && motonav_raster_decode(&r, px));
    assert(motonav_raster_px(px, 5, 3, 0, 2) == 0);
    // 头不认：调色板、宽 0、超 1300、每像素毫米 0、太短
    raster_head(p, 5, 3, 0x8000 | 2000);
    assert(!motonav_raster_head(p, n, &r));
    raster_head(p, 0, 3, 2000);
    assert(!motonav_raster_head(p, n, &r));
    raster_head(p, 1301, 3, 2000);
    assert(!motonav_raster_head(p, n, &r));
    raster_head(p, 5, 3, 0);
    assert(!motonav_raster_head(p, n, &r));
    assert(!motonav_raster_head(p, 15, &r));
}

// type 2：坐标系 7，起点 (1000, -2000)，点 (+10,0) (0,+20)，可选红绿灯
static size_t route_bytes(uint8_t *p, int lights)
{
    put16(p, 7); put32(p + 2, 1000); put32(p + 6, -2000); put16(p + 10, 3);
    put16(p + 12, 10); put16(p + 14, 0); put16(p + 16, 0); put16(p + 18, 20);
    size_t n = 20;
    if (lights < 0) return n;
    put16(p + n, lights);
    n += 2;
    for (int i = 0; i < lights; i++, n += 11) {
        put32(p + n, 1010); put32(p + n + 4, -1990); put16(p + n + 8, 1); p[n + 10] = 128;
    }
    return n;
}

static void test_route(void)
{
    uint8_t p[64];
    mn_route_t r;
    size_t n = route_bytes(p, -1);
    assert(motonav_route_parse(p, n, &r));
    assert(r.frame == 7 && r.x0 == 1000 && r.y0 == -2000 && r.n == 3 && r.lights == 0);
    int32_t x = r.x0, y = r.y0;
    motonav_route_step(&r, 1, &x, &y);
    assert(x == 1010 && y == -2000);
    motonav_route_step(&r, 2, &x, &y);
    assert(x == 1010 && y == -1980);
    n = route_bytes(p, 2);
    assert(motonav_route_parse(p, n, &r) && r.lights == 2);
    assert(!motonav_route_parse(p, n - 1, &r));    // 红绿灯不全
    assert(!motonav_route_parse(p, 21, &r));       // 红绿灯数只有一个字节
    assert(!motonav_route_parse(p, 19, &r));       // 点不全
    put16(p + 10, 0);
    assert(!motonav_route_parse(p, 20, &r));       // 点数 0
    put16(p + 10, 1);
    assert(motonav_route_parse(p, 12, &r) && r.n == 1);
}

static void test_bulk_store(void)
{
    static mn_bulk_t b;
    b.alloc = t_alloc;
    b.free = t_free;
    motonav_bulk_reset(&b);
    uint8_t data[40], p[64], t, id;
    size_t len;
    for (int i = 0; i < 40; i++) data[i] = (uint8_t)(i * 7);
    // type 2，三片乱序：20 + 15 + 5
    size_t n = mk_frag(p, 2, 9, 3, 2, data, 40, 35, 5);
    assert(!motonav_bulk_feed(&b, p, n, &t, &id) && s_allocs == 1);
    n = mk_frag(p, 2, 9, 3, 0, data, 40, 0, 20);
    assert(!motonav_bulk_feed(&b, p, n, &t, &id));
    assert(!motonav_bulk_take(&b, 2, &len));       // 没收齐拿不到
    n = mk_frag(p, 2, 9, 3, 1, data, 40, 20, 15);
    assert(motonav_bulk_feed(&b, p, n, &t, &id) && t == 2 && id == 9);
    uint8_t *d = motonav_bulk_take(&b, 2, &len);
    assert(d && len == 40 && memcmp(d, data, 40) == 0);
    t_free(d);
    assert(!motonav_bulk_take(&b, 2, &len));       // 只能取一次
    assert(motonav_bulk_feed(&b, p, n, &t, &id) && t == 2 && id == 9);   // 重复片：再回 K
    assert(!motonav_bulk_take(&b, 2, &len));

    // 解析不过 drop：同编号重发从头收
    n = mk_frag(p, 3, 4, 1, 0, data, 40, 0, 40);
    assert(motonav_bulk_feed(&b, p, n, &t, &id) && t == 3);
    d = motonav_bulk_take(&b, 3, &len);
    assert(d);
    t_free(d);
    motonav_bulk_drop(&b, 3);
    assert(motonav_bulk_feed(&b, p, n, &t, &id) && (d = motonav_bulk_take(&b, 3, &len)) != NULL);
    t_free(d);

    // 越界的片不收；超过类型上限整包丢弃
    n = mk_frag(p, 2, 10, 2, 0, data, 40, 30, 20);
    assert(!motonav_bulk_feed(&b, p, n, &t, &id));
    mk_bulk(p, 2, 11, 1, 0, MN_ROUTE_MAX_BYTES + 1);
    assert(!motonav_bulk_feed(&b, p, 15, &t, &id));
    // 类型 1 不存，收齐就回；类型 4（原路线，G16）存内容
    mk_bulk(p, 1, 1, 1, 0, 10);
    assert(motonav_bulk_feed(&b, p, 15, &t, &id) && t == 1 && !motonav_bulk_take(&b, 1, &len));
    n = mk_frag(p, 4, 1, 1, 0, data, 20, 0, 20);
    assert(motonav_bulk_feed(&b, p, n, &t, &id) && t == 4);
    d = motonav_bulk_take(&b, 4, &len);
    assert(d && len == 20);
    t_free(d);
    // 类型 5（全彩帧）存内容；6 起不认识：丢弃、不回 K（旧固件对 5 也是这样）
    n = mk_frag(p, 5, 1, 1, 0, data, 20, 0, 20);
    assert(motonav_bulk_feed(&b, p, n, &t, &id) && t == 5 && id == 1);
    d = motonav_bulk_take(&b, 5, &len);
    assert(d && len == 20 && memcmp(d, data, 20) == 0);
    t_free(d);
    mk_bulk(p, 5, 2, 1, 0, MAPFC_MAX_BYTES + 1);
    assert(!motonav_bulk_feed(&b, p, 15, &t, &id));
    n = mk_frag(p, 6, 1, 1, 0, data, 20, 0, 20);
    assert(!motonav_bulk_feed(&b, p, n, &t, &id));
    // 收到一半换了编号：旧缓冲释放
    n = mk_frag(p, 3, 5, 2, 0, data, 40, 0, 20);
    assert(!motonav_bulk_feed(&b, p, n, &t, &id));
    n = mk_frag(p, 3, 6, 2, 0, data, 40, 0, 20);
    assert(!motonav_bulk_feed(&b, p, n, &t, &id));
    motonav_bulk_reset(&b);
    assert(s_allocs == 0);
}

// ---- 地图位置平滑（A9）：表盘每 100 ms 取一次，定位每秒一个 ----
static float dang(float a, float b) { float d = fmodf(a - b + 540.0f, 360.0f) - 180.0f; return fabsf(d); }

static void test_pose(void)
{
    mn_pose_t p;
    float x, y, h, px, py, ph;
    const float D = 3.14159265f / 180.0f;

    // 第一个定位：原样显示，不外推（预览的静态场景靠这个和以前一样）
    mn_pose_reset(&p);
    mn_pose_fix(&p, 1000, 7, 10, 20, 33, 36);
    mn_pose_get(&p, 1000, &x, &y, &h);
    assert(x == 10 && y == 20 && h == 33);
    mn_pose_get(&p, 1700, &x, &y, &h);
    assert(x == 10 && y == 20 && h == 33);

    // 直线：往北 36 km/h（10 m/s），每秒一个定位。连续两个以后开始外推：画面在定位之前 0.3 s，
    // 每帧走 1 m 左右、不跳，帧间位移都差不多
    mn_pose_reset(&p);
    float prev = 0, maxstep = 0, minstep = 1e9f;
    for (int k = 0; k <= 10; k++) {
        int64_t t = 1000 + k * 1000;
        mn_pose_fix(&p, t, 7, 0, 10.0f * k, 0, 36);
        for (int f = 0; f < 10; f++) {
            int64_t now = t + f * 100;
            mn_pose_get(&p, now, &x, &y, &h);
            assert(fabsf(x) < 1e-3f && h == 0);
            if (k >= 3) {
                float truth = 10.0f * (now - 1000) / 1000.0f;
                assert(fabsf(y - (truth + 3.0f)) < 0.05f);   // 稳定后正好提前 300 ms
                float st = y - prev;
                if (st > maxstep) maxstep = st;
                if (st < minstep) minstep = st;
            }
            prev = y;
        }
    }
    assert(maxstep < 1.05f && minstep > 0.95f);
    // 定位断了：最多推到 1.5 s + 0.3 s 就停
    mn_pose_get(&p, 11000 + 5000, &x, &y, &h);
    assert(fabsf(y - (100 + 18)) < 0.05f);
    assert(!mn_pose_moving(&p, 11000 + 5000));
    // 车速 0：不外推
    mn_pose_reset(&p);
    mn_pose_fix(&p, 1000, 7, 0, 0, 0, 0);
    mn_pose_fix(&p, 2000, 7, 0, 0, 0, 0);
    mn_pose_get(&p, 2900, &x, &y, &h);
    assert(x == 0 && y == 0);

    // 匀速圆弧：10 m/s、每秒右转 20°（半径约 28.6 m）。定位取真实圆上的点，稳定后画面在真实位置往前 0.3 s 的地方
    mn_pose_reset(&p);
    const float V = 10, W = 20, R = V / (W * D);
    float maxerr = 0, maxlag = 0;
    for (int k = 0; k <= 8; k++) {
        float th = W * k * D;   // 圆心在 (R, 0)，从原点往北出发
        int64_t t = 1000 + k * 1000;
        mn_pose_fix(&p, t, 7, R - R * cosf(th), R * sinf(th), W * k, V * 3.6f);
        for (int f = 0; f < 10; f++) {
            int64_t now = t + f * 100;
            mn_pose_get(&p, now, &x, &y, &h);
            if (k < 3) continue;
            float tt = (now - 1000) / 1000.0f + 0.3f, ta = W * tt * D;
            float ex = x - (R - R * cosf(ta)), ey = y - R * sinf(ta);
            float e = sqrtf(ex * ex + ey * ey), lag = dang(h, W * tt);
            if (e > maxerr) maxerr = e;
            if (lag > maxlag) maxlag = lag;
        }
    }
    assert(maxerr < 0.05f);   // 推算和真实一样（误差只是浮点）
    assert(maxlag < 6.0f);    // 朝向一阶跟随，稳态落后约 20°/s × 0.22 s ≈ 4.4°

    // 定位跳变：直线走着，某个定位往东偏了 5 m。画面不跳：分几帧挪过去，0.4 s 后正好到新定位上
    mn_pose_reset(&p);
    for (int k = 0; k <= 3; k++) mn_pose_fix(&p, 1000 + k * 1000, 7, 0, 10.0f * k, 0, 36);
    mn_pose_get(&p, 4900, &px, &py, &ph);
    mn_pose_fix(&p, 5000, 7, 5, 40, 0, 36);
    float last = px, maxdx = 0;
    for (int f = 0; f <= 6; f++) {
        mn_pose_get(&p, 5000 + f * 100, &x, &y, &h);
        if (fabsf(x - last) > maxdx) maxdx = fabsf(x - last);
        if (f == 0) assert(fabsf(x - px) < 0.01f);   // 新定位到的那一刻还在原来的地方
        last = x;
        if (f >= 4) assert(fabsf(x - 5) < 1e-3f);    // 0.4 s 以后差值消完
    }
    assert(maxdx > 1.0f && maxdx < 1.8f);   // 5 m 分 4 帧走完，平滑阶梯中间两帧各约 1.7 m
    // 跳太远（> 50 m）直接过去
    mn_pose_fix(&p, 6000, 7, 500, 50, 0, 36);
    mn_pose_get(&p, 6000, &x, &y, &h);
    assert(fabsf(x - 500) < 1e-3f);

    // 急转：朝向从 0 一下变 90。按时间限速 70°/s：100 ms 一帧每帧不超过 7°，90° 不会快于 90/70 ≈ 1.3 s；
    // 限速段走完后剩约 19° 按时间常数收尾，1.3 s 时已转过 84° 以上
    mn_pose_reset(&p);
    mn_pose_fix(&p, 1000, 7, 0, 0, 0, 0);
    mn_pose_get(&p, 1900, &x, &y, &h);
    mn_pose_fix(&p, 2000, 7, 0, 0, 90, 0);
    float hp = h;
    for (int f = 0; f <= 13; f++) {
        mn_pose_get(&p, 2000 + f * 100, &x, &y, &h);
        assert(dang(h, hp) <= 7.0f + 1e-4f);
        assert(dang(h, 0) <= 7.0f * (f + 1) + 1e-3f);   // 从来不快于 70°/s
        hp = h;
    }
    assert(dang(h, 90) < 6.0f);   // 1.3 s
    // 帧密（20 ms 一帧）时同样是 70°/s：每帧不超过 1.4°
    mn_pose_fix(&p, 9000, 7, 0, 0, 270, 0);
    mn_pose_get(&p, 9000, &x, &y, &h);
    hp = h;
    for (int f = 1; f < 20; f++) {
        mn_pose_get(&p, 9000 + f * 20, &x, &y, &h);
        assert(dang(h, hp) <= 1.4f + 1e-4f);
        hp = h;
    }
    // 时间常数：小转角（5°）不触限速，0.22 s 后剩约 1/e
    mn_pose_reset(&p);
    mn_pose_fix(&p, 1000, 7, 0, 0, 0, 0);
    mn_pose_get(&p, 1000, &x, &y, &h);
    mn_pose_fix(&p, 2000, 7, 0, 0, 5, 0);
    mn_pose_get(&p, 2000, &x, &y, &h);
    float r0 = dang(h, 5);
    for (int f = 1; f <= 11; f++) mn_pose_get(&p, 2000 + f * 20, &x, &y, &h);
    assert(fabsf(dang(h, 5) / r0 - expf(-1)) < 0.01f);
    // 换坐标系：直接过去
    mn_pose_fix(&p, 10000, 8, 1, 2, 45, 36);
    mn_pose_get(&p, 10000, &x, &y, &h);
    assert(x == 1 && y == 2 && h == 45);
}

static void test_map(void)
{
    mn_map_t m = {0}, part = {0};
    uint8_t p[64];
    size_t n = raster_head(p, 5, 3, 2000);
    p[n++] = 0x00; p[n++] = 0x21; p[n++] = 0x32; p[n++] = 0x13; p[n++] = 0x40;
    assert(motonav_map_build(&part, 3, p, n, t_alloc) && part.have && s_allocs == 1);
    motonav_map_swap(&m, &part, 3);
    assert(m.have && !part.have && m.seq == 1 && motonav_raster_px(m.px, 5, 3, 3, 1) == 3);
    motonav_map_free(&part, t_free);
    // 不合格的不换
    p[n - 1] = 0x44;
    assert(!motonav_map_build(&part, 3, p, n, t_alloc) && !part.have && s_allocs == 1);
    // 路线：拷一份，指针指向副本
    n = route_bytes(p, 1);
    assert(motonav_map_build(&part, 2, p, n, t_alloc));
    memset(p, 0, sizeof p);
    motonav_map_swap(&m, &part, 2);
    assert(m.have_route && m.route.n == 3 && m.route.x0 == 1000 && m.route.lights == 1 && m.seq == 2);
    motonav_map_free(&part, t_free);
    // 每点弯急跟路线一起算好：route_bytes 的路线先东 10 m 再北 20 m，两段都不到 25 m 窗，转角 90° 算急弯
    assert(m.route.curv && m.route.curv[1] == MN_CURV_SHARP && m.route.curv[0] == MN_CURV_EASY);
    // 原路线（type 4）：格式同路线，后面多出来的字节不管；点数 < 2 不要
    n = route_bytes(p, 1);
    assert(motonav_map_build(&part, 4, p, n, t_alloc) && part.have_ghost && part.ghost.n == 3 && part.ghost.lights == 0);
    motonav_map_swap(&m, &part, 4);
    assert(m.have_ghost && !part.have_ghost && m.have_route && m.seq == 3);
    motonav_map_free(&part, t_free);
    put16(p + 10, 1);
    assert(!motonav_map_build(&part, 4, p, 12, t_alloc) && !part.have_ghost);
    // 协议 2.15：超过 6000 点、长度不够 12 + 4×(n−1) 都不合格（不回 K）
    {
        size_t big = 12 + 4 * (size_t)MN_GHOST_MAX_PTS;
        uint8_t *g = calloc(1, big);
        put16(g + 10, MN_GHOST_MAX_PTS);
        assert(motonav_map_build(&part, 4, g, 12 + 4 * (MN_GHOST_MAX_PTS - 1), t_alloc) && part.ghost.n == MN_GHOST_MAX_PTS);
        motonav_map_free(&part, t_free);
        assert(!motonav_map_build(&part, 4, g, 12 + 4 * (MN_GHOST_MAX_PTS - 1) - 1, t_alloc));
        put16(g + 10, MN_GHOST_MAX_PTS + 1);
        assert(!motonav_map_build(&part, 4, g, big, t_alloc) && !part.have_ghost);
        free(g);
    }
    motonav_map_free(&m, t_free);
    assert(s_allocs == 0 && !m.have_ghost);
}

// ---- 弯急（G8）：直线、缓弯、急弯、掉头 ----
static size_t mk_route(uint8_t *p, const int16_t (*d)[2], int n)
{
    memset(p, 0, 12);
    put16(p, 1);
    put16(p + 10, (uint16_t)(n + 1));
    for (int i = 0; i < n; i++) {
        put16(p + 12 + 4 * i, (uint16_t)d[i][0]);
        put16(p + 14 + 4 * i, (uint16_t)d[i][1]);
    }
    return 12 + 4 * (size_t)n;
}

static void test_curv(void)
{
    static uint8_t p[12 + 4 * 400];
    static int16_t d[400][2];
    uint8_t c[401];
    mn_route_t r;
    // 直线 200 m（每 5 m 一点）：全绿
    for (int i = 0; i < 40; i++) d[i][0] = 0, d[i][1] = 5;
    assert(motonav_route_parse(p, mk_route(p, d, 40), &r));
    motonav_route_curv(&r, c);
    for (int i = 0; i < 41; i++) assert(c[i] == MN_CURV_EASY);
    // 直角右转（北 100 m 再东 100 m，每 5 m 一点）：拐点前后 25 m 内是急弯，再往外是直的
    for (int i = 0; i < 20; i++) d[i][0] = 0, d[i][1] = 5;
    for (int i = 20; i < 40; i++) d[i][0] = 5, d[i][1] = 0;
    assert(motonav_route_parse(p, mk_route(p, d, 40), &r));
    motonav_route_curv(&r, c);
    assert(c[20] == MN_CURV_SHARP && c[0] == MN_CURV_EASY && c[40] == MN_CURV_EASY && c[10] == MN_CURV_EASY);
    // 稀疏点（一段 500 m）也按 25 m 插值：拐点照样是急弯，两头是直的
    int16_t sp[2][2] = {{0, 500}, {500, 0}};
    assert(motonav_route_parse(p, mk_route(p, sp, 2), &r));
    motonav_route_curv(&r, c);
    assert(c[0] == MN_CURV_EASY && c[1] == MN_CURV_SHARP && c[2] == MN_CURV_EASY);
    // 圆弧（每 5 m 一点，坐标取整到米）：两条 25 m 弦差 25/R 弧度。半径 200 m 7°，绿；60 m 24°，黄；30 m 48°，红
    for (int k = 0; k < 3; k++) {
        float R = k == 2 ? 30.0f : k ? 60.0f : 200.0f, fx = 0, fy = 0;
        int16_t px = 0, py = 0;
        for (int i = 0; i < 60; i++) {
            float a = (i + 1) * 5.0f / R;
            fx = R - R * cosf(a);
            fy = R * sinf(a);
            int16_t nx = (int16_t)lroundf(fx), ny = (int16_t)lroundf(fy);
            d[i][0] = nx - px;
            d[i][1] = ny - py;
            px = nx;
            py = ny;
        }
        assert(motonav_route_parse(p, mk_route(p, d, 60), &r));
        motonav_route_curv(&r, c);
        int want = k == 2 ? MN_CURV_SHARP : k ? MN_CURV_MID : MN_CURV_EASY;
        for (int i = 6; i < 54; i++) if (c[i] != want) { printf("R %.0f i %d c %d\n", R, i, c[i]); assert(0); }
    }
    // 掉头（北 100 再南 100）：急弯；只有一个点：绿
    for (int i = 0; i < 20; i++) d[i][0] = 0, d[i][1] = 5;
    for (int i = 20; i < 40; i++) d[i][0] = 0, d[i][1] = -5;
    assert(motonav_route_parse(p, mk_route(p, d, 40), &r));
    motonav_route_curv(&r, c);
    assert(c[20] == MN_CURV_SHARP && motonav_route_seg_curv(&(mn_route_t){.n = 41, .curv = c}, 19) == MN_CURV_SHARP);
    assert(motonav_route_parse(p, mk_route(p, d, 0), &r) && r.n == 1);
    motonav_route_curv(&r, c);
    assert(c[0] == MN_CURV_EASY);
}

// ---- G 系列新命令：#b #J #w #Q #z #o ----
static void test_gseries(void)
{
    mn_msg_t m = parse("#b,70");
    assert(m.kind == MN_BRIGHT && m.bright == 70);
    assert(parse("#b,1").bright == 5 && parse("#b,999").bright == 255);
    assert(parse("#b,x").kind == MN_IGNORE && parse("#b").kind == MN_IGNORE);
    assert(parse("#J").kind == MN_WAYPOINT && parse("#J,1").kind == MN_IGNORE);
    assert(parse("#o").kind == MN_GHOST_OFF && parse("#O").kind == MN_IGNORE);
    m = parse("#w,1");
    assert(m.kind == MN_CLEAN && m.on);
    m = parse("#Q,0");
    assert(m.kind == MN_CURVE && !m.on);
    m = parse("#z,1");
    assert(m.kind == MN_CRUISE && m.on);
    assert(parse("#z,").kind == MN_IGNORE && parse("#Q,a").kind == MN_IGNORE && parse("#w,1,2").kind == MN_IGNORE);
}

// ---- 导航附加：#k #j #g #y #h #x #O #M ----
static void test_nav_extras(void)
{
    mn_msg_t m = parse("#k,60,300");
    assert(m.kind == MN_LIMIT && m.limit == 60 && m.limit_dist == 300);
    m = parse("#k");
    assert(m.kind == MN_LIMIT && m.limit == 0);
    assert(parse("#k,60").limit == 0);           // 缺距离 = 收起

    m = parse("#j,0f13ff");
    assert(m.kind == MN_LANES && m.lanes.n == 3);
    assert(m.lanes.bg[0] == 0 && m.lanes.fr[0] == 0xF && m.lanes.bg[1] == 1 && m.lanes.fr[1] == 3);
    assert(m.lanes.bg[2] == 0xF && m.lanes.fr[2] == 0xF);
    assert(parse("#j,00112233445566778899").lanes.n == 8);  // 最多 8 车道
    m = parse("#j");
    assert(m.kind == MN_LANES && m.lanes.n == 0);

    m = parse("#g,140");
    assert(m.kind == MN_LIGHT && m.light_m == 140);
    assert(parse("#g").light_m == -1);

    m = parse("#y,1");
    assert(m.kind == MN_REROUTE && m.on);
    assert(!parse("#y,0").on);
    m = parse("#h,4");
    assert(m.kind == MN_FASTER && m.faster_min == 4);
    assert(parse("#h").faster_min == -1);
    m = parse("#x,1");
    assert(m.kind == MN_GPS_WEAK && m.on);

    m = parse("#O70600/83/96");
    assert(m.kind == MN_STATS && m.stat_m == 70600 && m.stat_min == 83 && m.stat_max_kmh == 96);
    m = parse("#O850/4");
    assert(m.kind == MN_STATS && m.stat_m == 850 && m.stat_min == 4 && m.stat_max_kmh == -1);
    assert(parse("#O850").kind == MN_IGNORE);

    m = parse("#M0");
    assert(m.kind == MN_PROG && !m.on);
    assert(parse("#M1").on);
    assert(parse("#M2").kind == MN_IGNORE);
}

// ---- #e 行程、#u 路况、行程进度换算 ----
static void test_trip_traffic(void)
{
    mn_msg_t m = parse("#e,12300,1432,8");
    assert(m.kind == MN_TRIP && m.trip_ok && m.remain_m == 12300 && m.eta_hhmm == 1432 && m.lights == 8);
    m = parse("#e,abc");
    assert(m.kind == MN_TRIP && !m.trip_ok);

    m = parse("#u,100,400,2,900,1500,4");
    assert(m.kind == MN_TRAFFIC && m.traf.n == 2);
    assert(m.traf.seg[1].a == 900 && m.traf.seg[1].b == 1500 && m.traf.seg[1].st == 4);
    m = parse("#u");
    assert(m.kind == MN_TRAFFIC && m.traf.n == 0);

    mn_prog_t p;
    motonav_prog_reset(&p);
    assert(motonav_prog_permille(&p) == -1);
    motonav_prog_feed(&p, 10000, 0);
    assert(motonav_prog_permille(&p) == 0);
    motonav_prog_feed(&p, 9900, 1000);           // 走了 100 米
    assert(p.done_m == 100 && motonav_prog_permille(&p) == 10);
    motonav_prog_feed(&p, 5000, 2000);           // 1 秒少 4900 米：重新规划，不计
    assert(p.done_m == 100 && p.base_m == 100);
    motonav_prog_feed(&p, 4900, 3000);
    assert(p.done_m == 200);
    // 路况 [0, 400) 是新路线起点后的 0..400 米，已走了 100 米，只画 300..500 / 5100
    int a, b;
    assert(motonav_traf_span(&p, 0, 400, &a, &b));
    assert(a == 200 * 1000 / 5100 && b == 500 * 1000 / 5100);
    assert(!motonav_traf_span(&p, 0, 50, &a, &b));   // 整段已走过
    assert(motonav_traf_span(&p, 4000, 99999, &a, &b) && b == 1000);  // 超出终点截断
    // 太短的路线不显示
    motonav_prog_reset(&p);
    motonav_prog_feed(&p, 200, 0);
    assert(motonav_prog_permille(&p) == -1);
}

// ---- #c 电子眼、前方最近 ----
static void test_cams(void)
{
    mn_msg_t m = parse("#c,4097,100,500,60,2,-300,0,0,16");
    assert(m.kind == MN_CAMS && m.cams.frame == 4097 && m.cams.n == 2);
    assert(m.cams.cam[0].x == 100 && m.cams.cam[0].y == 500 && m.cams.cam[0].limit == 60 && m.cams.cam[0].icon == 2);
    assert(m.cams.cam[1].x == -300 && m.cams.cam[1].icon == 16);
    m = parse("#c");
    assert(m.kind == MN_CAMS && m.cams.n == 0);
    m = parse("#c,1,0,0,0,99");
    assert(m.cams.cam[0].icon == 0);             // 越界图标当电子眼

    // 位置 (0,0) 朝北：(100,500) 在前方 510 米；(-300,0) 在正西不算前方
    m = parse("#c,4097,100,500,60,2,-300,0,0,16");
    int d;
    assert(motonav_cam_ahead(&m.cams, 4097, 0, 0, 0, 1000, &d) == 0 && d == 510);
    assert(motonav_cam_ahead(&m.cams, 4097, 0, 0, 270, 1000, &d) == 1 && d == 300);  // 朝西
    assert(motonav_cam_ahead(&m.cams, 4097, 0, 0, 180, 1000, &d) == -1);             // 朝南：都在身后或侧面
    assert(motonav_cam_ahead(&m.cams, 4097, 0, 0, 0, 400, &d) == -1);                // 超出范围
    assert(motonav_cam_ahead(&m.cams, 7, 0, 0, 0, 1000, &d) == -1);                  // 坐标系不同
}

// ---- #W #WX #WXRESET ----
static void test_weather(void)
{
    mn_msg_t m = parse("#W,11,20,20:46,H,5,21,11,21,0,22,11,21,10,23,11,20,0,0,11,20,0,1,11,19,30");
    assert(m.kind == MN_WEATHER && m.weather.icon == 11 && m.weather.temp == 20);
    assert(strcmp(m.weather.time, "20:46") == 0 && m.weather.hourly && m.weather.n == 5);
    assert(m.weather.f[1][0] == 22 && m.weather.f[1][3] == 10 && m.weather.f[4][2] == 19);
    m = parse("#W,3,-5,08:00,D,4,0,3,2,-6,2,6,0,-8,3,1,4,-2,4,0,5,1");
    assert(m.kind == MN_WEATHER && !m.weather.hourly && m.weather.n == 4 && m.weather.temp == -5);
    assert(m.weather.f[3][0] == 4 && m.weather.f[3][3] == 1);
    m = parse("#W,0,30,12:00,H,3,13,0,30,0,14,0");  // 第 2 组不全：只要第 1 组
    assert(m.kind == MN_WEATHER && m.weather.n == 1);
    assert(parse("#W,0,30").kind == MN_IGNORE);
    assert(parse("#W,12,30,12:00,H,0").kind == MN_IGNORE);  // 图标越界

    m = parse("#WX,42,1,3,4,123456789,0,25,-1,9999");
    assert(m.kind == MN_WX && m.wx.aqi == 42 && m.wx.alerts == 1 && m.wx.level == 3);
    assert(m.wx.rain_n == 4 && m.wx.alert_tag == 123456789 && m.wx.rain[2] == -1 && m.wx.rain[3] == 9999);
    m = parse("#WX,-1,0,0,0,0");
    assert(m.kind == MN_WX && m.wx.aqi == -1 && m.wx.rain_n == 0);
    assert(parse("#WX,42,1,3,4,7,0,25").kind == MN_IGNORE);  // 雨量不够格数
    assert(parse("#WX,42,1,3,25,7").kind == MN_IGNORE);      // 超 24 格
    assert(parse("#WXRESET").kind == MN_WX_RESET);
}

// ---- #Z #ZACK #i ----
static void test_music_call(void)
{
    mn_msg_t m = parse("#Z,1,0,7");
    assert(m.kind == MN_MUSIC && m.music_have && !m.music_playing && m.music_actions == 7);
    m = parse("#ZACK,3");
    assert(m.kind == MN_MUSIC_ACK && m.ack == 3);
    assert(parse("#ZACK,9").ack == 5);
    assert(parse("#Z,1").kind == MN_IGNORE);

    m = parse("#i,1,13800138000");
    assert(m.kind == MN_CALL && m.on && strcmp(m.call_num, "13800138000") == 0);
    m = parse("#i,1,+8613800138000123456");
    assert(strlen(m.call_num) == 16);
    m = parse("#i,1,");
    assert(m.kind == MN_CALL && m.on && m.call_num[0] == 0);
    m = parse("#i,0");
    assert(m.kind == MN_CALL && !m.on);
}

// ---- 'B' 文字图片拼装 ----
static size_t mk_img(uint8_t *p, int slot, int id, int part, int parts, int w, int h, int off,
                     const uint8_t *data, size_t n)
{
    p[0] = 'B'; p[1] = slot; p[2] = id; p[3] = part; p[4] = parts;
    p[5] = w & 0xFF; p[6] = w >> 8; p[7] = h; p[8] = off & 0xFF; p[9] = off >> 8;
    memcpy(p + 10, data, n);
    return 10 + n;
}

static void test_img(void)
{
    static uint8_t bufs[MN_IMG_SLOTS][2][MN_IMG_MAX];
    mn_img_t im[MN_IMG_SLOTS];
    for (int i = 0; i < MN_IMG_SLOTS; i++) { im[i].show = bufs[i][0]; im[i].recv = bufs[i][1]; }
    motonav_img_reset(im);

    // 一张 5×3 的图：每行 3 字节，共 9 字节，分 2 片乱序到
    uint8_t px[9] = {0x0F, 0x12, 0x30, 0xA0, 0x00, 0x50, 0xFF, 0xFF, 0xF0};
    uint8_t pk[600];
    size_t n = mk_img(pk, 0, 7, 1, 2, 5, 3, 5, px + 5, 4);
    assert(motonav_img_feed(im, pk, n) == -1);
    assert(im[0].w == 0);                          // 没收齐不换图
    n = mk_img(pk, 0, 7, 1, 2, 5, 3, 5, px + 5, 4);
    assert(motonav_img_feed(im, pk, n) == -1);     // 重复片
    n = mk_img(pk, 0, 7, 0, 2, 5, 3, 0, px, 5);
    assert(motonav_img_feed(im, pk, n) == 0);
    assert(im[0].w == 5 && im[0].h == 3 && memcmp(im[0].show, px, 9) == 0);
    assert(motonav_img_px(im[0].show, 5, 0, 0) == 0 && motonav_img_px(im[0].show, 5, 1, 0) == 0xF);
    assert(motonav_img_px(im[0].show, 5, 4, 0) == 3 && motonav_img_px(im[0].show, 5, 0, 1) == 0xA);

    // 新图收到一半时旧图照常显示；编号变了从头收
    uint8_t px2[9] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
    n = mk_img(pk, 0, 8, 0, 2, 5, 3, 0, px2, 5);
    assert(motonav_img_feed(im, pk, n) == -1);
    assert(memcmp(im[0].show, px, 9) == 0);
    n = mk_img(pk, 0, 9, 1, 2, 5, 3, 5, px2 + 5, 4);   // 编号 9：8 的第 0 片作废
    assert(motonav_img_feed(im, pk, n) == -1);
    n = mk_img(pk, 0, 9, 0, 2, 5, 3, 0, px2, 5);
    assert(motonav_img_feed(im, pk, n) == 0 && memcmp(im[0].show, px2, 9) == 0);

    // 各栏独立；w=0 清空
    n = mk_img(pk, 5, 1, 0, 1, 2, 1, 0, (const uint8_t[]){0xF0}, 1);
    assert(motonav_img_feed(im, pk, n) == 5 && im[5].w == 2 && im[0].w == 5);
    n = mk_img(pk, 5, 2, 0, 1, 0, 0, 0, NULL, 0);
    assert(motonav_img_feed(im, pk, n) == 5 && im[5].w == 0);

    // S3 扩展栏 12–15（通知标题、正文、保留）照收
    for (int sl = 12; sl < 16; sl++) {
        n = mk_img(pk, sl, 1, 0, 1, 2, 1, 0, (const uint8_t[]){0xF0}, 1);
        assert(motonav_img_feed(im, pk, n) == sl && im[sl].w == 2);
    }
    // 丢弃：栏越界、超大、片数超 32、太短
    n = mk_img(pk, 16, 1, 0, 1, 2, 1, 0, (const uint8_t[]){0}, 1);
    assert(motonav_img_feed(im, pk, n) == -1);
    n = mk_img(pk, 1, 1, 0, 1, 400, 100, 0, NULL, 0);  // 200*100 = 20000 > 16384
    assert(motonav_img_feed(im, pk, n) == -1);
    n = mk_img(pk, 1, 1, 0, 33, 10, 1, 0, NULL, 0);
    assert(motonav_img_feed(im, pk, n) == -1);
    assert(motonav_img_feed(im, pk, 9) == -1);
    // 偏移越界的数据不写出界
    n = mk_img(pk, 1, 3, 0, 1, 4, 1, 1, (const uint8_t[]){0xAA, 0xBB, 0xCC}, 3);
    assert(motonav_img_feed(im, pk, n) == 1 && im[1].w == 4);
    assert(im[1].show[1] == 0xAA);

    // 32 片的图：全部收齐才换
    uint8_t big[64];
    for (int i = 0; i < 64; i++) big[i] = i;
    for (int k = 0; k < 32; k++) {
        n = mk_img(pk, 3, 1, k, 32, 128, 1, k * 2, big + k * 2, 2);
        assert(motonav_img_feed(im, pk, n) == (k == 31 ? 3 : -1));
    }
    assert(im[3].w == 128 && memcmp(im[3].show, big, 64) == 0);
}

int main(void)
{
    mn_msg_t m;

    // 导航：方向,距离
    m = parse("R,300");
    assert(m.kind == MN_NAV && m.dir == 'R' && m.dist_m == 300 && !m.has_angle);
    m = parse("A,0");
    assert(m.kind == MN_NAV && m.dir == 'A' && m.dist_m == 0);
    // 两字符方向
    m = parse("SL,80");
    assert(m.kind == MN_NAV && m.dir == 'l' && m.dist_m == 80);
    assert(parse("SR,5").dir == 'r');

    // 角度：符号一致才用，夹到 ±150
    m = parse("L,153,-128");
    assert(m.kind == MN_NAV && m.has_angle && m.angle == -128);
    m = parse("R,10,170");
    assert(m.has_angle && m.angle == 150);
    m = parse("R,10,-30");
    assert(m.kind == MN_NAV && !m.has_angle);
    m = parse("S,500,20");
    assert(m.kind == MN_NAV && !m.has_angle);

    // 首尾空白去掉
    m = parse("  U,42\r\n");
    assert(m.kind == MN_NAV && m.dir == 'U' && m.dist_m == 42 && !m.has_angle);
    // 掉头带角度（S3 扩展）：正 = 右掉头记 180，负记 -180，0 不算角度
    m = parse("U,42,180");
    assert(m.kind == MN_NAV && m.dir == 'U' && m.has_angle && m.angle == 180);
    m = parse("U,42,30");
    assert(m.has_angle && m.angle == 180);
    m = parse("U,42,-180");
    assert(m.kind == MN_NAV && m.has_angle && m.angle == -180);
    m = parse("U,42,0");
    assert(m.kind == MN_NAV && !m.has_angle);

    // 车速
    m = parse("#v,42");
    assert(m.kind == MN_SPEED && m.speed_kmh == 42);
    m = parse("#p,12345,-100,200,90,37");
    assert(m.kind == MN_POS && m.speed_kmh == 37 && m.frame == 12345 && m.x_dm == -100 && m.y_dm == 200 && m.hdg == 90);
    assert(parse("#p,1,2,3").kind == MN_IGNORE);

    // 清屏
    assert(parse("C").kind == MN_CLEAR);

    // 忽略：心跳、其他 # 指令、不认识的方向、坏数字
    assert(parse("P").kind == MN_IGNORE);
    assert(parse("#t,3").kind == MN_IGNORE);   // #b 亮度 G2 起认（test_gseries）
    // #n 夜间配色（协议 2.5）：只认 0/1
    mn_msg_t nm = parse("#n,1");
    assert(nm.kind == MN_NIGHT && nm.on);
    nm = parse(" #n,0 ");
    assert(nm.kind == MN_NIGHT && !nm.on);
    assert(parse("#n,2").kind == MN_IGNORE);
    assert(parse("#n").kind == MN_IGNORE);
    assert(parse("#n,10").kind == MN_IGNORE);
    assert(parse("#D37").kind == MN_IGNORE);
    assert(parse("X,100").kind == MN_IGNORE);
    assert(parse("R,abc").kind == MN_IGNORE);
    assert(parse("R,-5").kind == MN_IGNORE);
    assert(parse("#v,").kind == MN_IGNORE);
    assert(parse("").kind == MN_IGNORE);
    assert(parse("CC").kind == MN_IGNORE);

    // 大块数据：收齐才回 K，乱序、重复都算对
    static mn_bulk_t b;
    uint8_t p[32], t, id;
    motonav_bulk_reset(&b);
    size_t n = mk_bulk(p, 2, 7, 3, 2, 1000);
    assert(!motonav_bulk_feed(&b, p, n, &t, &id));
    mk_bulk(p, 2, 7, 3, 0, 1000);
    assert(!motonav_bulk_feed(&b, p, n, &t, &id));
    assert(!motonav_bulk_feed(&b, p, n, &t, &id));  // 重复片不计数
    mk_bulk(p, 2, 7, 3, 1, 1000);
    assert(motonav_bulk_feed(&b, p, n, &t, &id) && t == 2 && id == 7);
    // 收齐后再来一片：再回一次
    assert(motonav_bulk_feed(&b, p, n, &t, &id) && t == 2 && id == 7);

    // 编号变了从头收；别的类型互不干扰
    mk_bulk(p, 2, 8, 2, 0, 500);
    assert(!motonav_bulk_feed(&b, p, n, &t, &id));
    mk_bulk(p, 1, 1, 1, 0, 10);
    assert(motonav_bulk_feed(&b, p, n, &t, &id) && t == 1 && id == 1);
    mk_bulk(p, 2, 8, 2, 1, 500);
    assert(motonav_bulk_feed(&b, p, n, &t, &id) && t == 2 && id == 8);

    // 坏包丢弃（type 6 起不认识）
    mk_bulk(p, 6, 1, 1, 0, 10);
    assert(!motonav_bulk_feed(&b, p, n, &t, &id));
    mk_bulk(p, 3, 1, 2, 2, 10);  // seq >= parts
    assert(!motonav_bulk_feed(&b, p, n, &t, &id));
    mk_bulk(p, 3, 1, 1, 0, 0);   // total == 0
    assert(!motonav_bulk_feed(&b, p, n, &t, &id));
    assert(!motonav_bulk_feed(&b, p, 10, &t, &id));  // 太短

    test_nav_extras();
    test_trip_traffic();
    test_cams();
    test_weather();
    test_music_call();
    test_img();
    test_raster();
    test_route();
    test_bulk_store();
    test_map();
    test_curv();
    test_gseries();
    test_pose();

    puts("test_motonav ok");
    return 0;
}
