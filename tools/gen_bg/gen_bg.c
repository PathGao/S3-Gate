// 表盘底图生成器：在电脑上按像素算出静态底图（渐变、发光、阴影、刻度纹理），
// 写成 LVGL 9 的 RGB565 图片 C 数组到 main/dials/assets/bg_*.c，同时出一张 PNG 预览。
// 只画不会变的部分；数字、指针、进度弧由表盘用 LVGL 叠在上面。
// 用法：tools/gen_bg.sh（编译并运行本文件）。几何常量和表盘共用 main/dials/assets/geom.h。
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "geom.h"

#define W 466
#define C 233.0f
#define PI 3.14159265f

typedef struct { float r, g, b; } col_t;
static col_t px[W * W];

static col_t hex(uint32_t h) { return (col_t){((h >> 16) & 255) / 255.f, ((h >> 8) & 255) / 255.f, (h & 255) / 255.f}; }
static col_t mixc(col_t a, col_t b, float t) { return (col_t){a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float sstep(float a, float b, float x) { float t = clampf((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t); }
// 有符号距离 d（形状内为负）换成抗锯齿覆盖率
static float cov(float d) { return clampf(0.5f - d, 0, 1); }

static void blend(int i, col_t c, float a)
{
    if (a <= 0) return;
    if (a > 1) a = 1;
    px[i] = mixc(px[i], c, a);
}
static void add(int i, col_t c, float a)
{
    px[i].r += c.r * a; px[i].g += c.g * a; px[i].b += c.b * a;
}

#define EACH for (int y = 0; y < W; y++) for (int x = 0; x < W; x++)
#define I (y * W + x)
#define FX (x + 0.5f)
#define FY (y + 0.5f)

// LVGL 角度：0° 在 3 点钟，顺时针。返回 0..360
static float ang_of(float x, float y)
{
    float a = atan2f(y - C, x - C) * 180 / PI;
    return a < 0 ? a + 360 : a;
}
// 角 a 在 [a0, a0+sw] 内的位置 0..1，不在里面返回负数；out 给出离最近端点的角距离（度）
static float in_sweep(float a, float a0, float sw, float *out)
{
    float d = fmodf(a - a0 + 720, 360);
    if (d <= sw) { if (out) *out = 0; return d / sw; }
    float e1 = d - sw, e2 = 360 - d;   // 过了终点多少度、离起点还差多少度
    if (out) *out = e1 < e2 ? e1 : e2;
    return e1 < e2 ? -1 : -2;
}

// ---- 形状 ----
static float sd_rrect(float x, float y, float x0, float y0, float x1, float y1, float r)
{
    float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, hx = (x1 - x0) / 2 - r, hy = (y1 - y0) / 2 - r;
    float qx = fabsf(x - cx) - hx, qy = fabsf(y - cy) - hy;
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
    return sqrtf(ox * ox + oy * oy) + fminf(fmaxf(qx, qy), 0) - r;
}
static float sd_seg(float x, float y, float ax, float ay, float bx, float by)
{
    float px_ = x - ax, py = y - ay, dx = bx - ax, dy = by - ay;
    float h = clampf((px_ * dx + py * dy) / (dx * dx + dy * dy), 0, 1);
    float ex = px_ - dx * h, ey = py - dy * h;
    return sqrtf(ex * ex + ey * ey);
}

static void fill(col_t c) { EACH px[I] = c; }

// 径向渐变：圆心处 c0，半径 r 处 c1
static void radial(col_t c0, col_t c1, float r)
{
    EACH { float d = hypotf(FX - C, FY - C); px[I] = mixc(c0, c1, sstep(0, r, d)); }
}

// 竖直渐变圆角矩形
static void rrect_v(float x0, float y0, float x1, float y1, float r, col_t top, col_t bot, float a)
{
    for (int y = (int)y0 - 1; y <= (int)y1 + 1; y++)
        for (int x = (int)x0 - 1; x <= (int)x1 + 1; x++) {
            if (x < 0 || y < 0 || x >= W || y >= W) continue;
            float c = cov(sd_rrect(FX, FY, x0, y0, x1, y1, r));
            if (c > 0) blend(I, mixc(top, bot, clampf((FY - y0) / (y1 - y0), 0, 1)), c * a);
        }
}
static void rrect_stroke(float x0, float y0, float x1, float y1, float r, float w, col_t c, float a)
{
    EACH {
        float d = fabsf(sd_rrect(FX, FY, x0, y0, x1, y1, r)) - w / 2;
        float k = cov(d);
        if (k > 0) blend(I, c, k * a);
    }
}
// 柔和阴影 / 光晕：形状外 blur 像素内逐渐消失
static void shadow(float x0, float y0, float x1, float y1, float r, float blur, col_t c, float a)
{
    EACH {
        float d = sd_rrect(FX, FY, x0, y0, x1, y1, r);
        if (d < blur) blend(I, c, a * (1 - sstep(-blur * 0.3f, blur, d)));
    }
}
// 圆环带 [r0, r1]，角度范围 [a0, a0+sw]，颜色按位置 t 取 fn
typedef col_t (*grad_fn)(float t, float rr);   // t 沿弧 0..1，rr 径向 0..1（内→外）
static void ring(float r0, float r1, float a0, float sw, grad_fn fn, float a)
{
    EACH {
        float d = hypotf(FX - C, FY - C);
        float k = cov(fmaxf(r0 - d, d - r1));
        if (k <= 0) continue;
        float out;
        float t = sw >= 360 ? ang_of(FX, FY) / 360 : in_sweep(ang_of(FX, FY), a0, sw, &out);
        if (t < 0) { k *= cov(out * PI / 180 * d); if (k <= 0) continue; t = t == -1 ? 1 : 0; }
        blend(I, fn(clampf(t, 0, 1), (d - r0) / (r1 - r0)), k * a);
    }
}
// 发光细环：半径 r 处最亮，sigma 像素高斯衰减，加法混合
static void glow_ring(float r, float sigma, col_t c, float a)
{
    EACH { float d = hypotf(FX - C, FY - C) - r; float g = expf(-d * d / (2 * sigma * sigma)); if (g > 0.003f) add(I, c, g * a); }
}
// 一圈刻度：r 是外沿，n 格（n+1 根），每 major 根一根长的
static void ticks(float r, float a0, float sw, int n, int major, float len, float lenm, float w, float wm, col_t c, col_t cm)
{
    for (int i = 0; i <= n; i++) {
        if (sw >= 360 && i == n) break;
        bool mj = major > 0 && i % major == 0;
        float a = (a0 + sw * i / n) * PI / 180, l = mj ? lenm : len, ww = mj ? wm : w;
        float ax = C + cosf(a) * r, ay = C + sinf(a) * r, bx = C + cosf(a) * (r - l), by = C + sinf(a) * (r - l);
        int x0 = (int)fminf(ax, bx) - 4, x1 = (int)fmaxf(ax, bx) + 4, y0 = (int)fminf(ay, by) - 4, y1 = (int)fmaxf(ay, by) + 4;
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++) {
                if (x < 0 || y < 0 || x >= W || y >= W) continue;
                float k = cov(sd_seg(FX, FY, ax, ay, bx, by) - ww / 2);
                if (k > 0) blend(I, mj ? cm : c, k);
            }
    }
}
static void line(float ax, float ay, float bx, float by, float w, col_t c, float a)
{
    int x0 = (int)fminf(ax, bx) - 3, x1 = (int)fmaxf(ax, bx) + 3, y0 = (int)fminf(ay, by) - 3, y1 = (int)fmaxf(ay, by) + 3;
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++) {
            if (x < 0 || y < 0 || x >= W || y >= W) continue;
            float k = cov(sd_seg(FX, FY, ax, ay, bx, by) - w / 2);
            if (k > 0) blend(I, c, k * a);
        }
}
// 圆外涂黑（屏幕本来就是圆的，预览和压缩都更干净）
static void clip_circle(void)
{
    EACH { float k = cov(hypotf(FX - C, FY - C) - C); px[I] = mixc((col_t){0, 0, 0}, px[I], k); }
}
// 细微噪点，消除大面积渐变在 RGB565 下的色带
static void dither(void)
{
    uint32_t s = 12345;
    EACH {
        s = s * 1664525u + 1013904223u;
        float n = ((s >> 8) & 0xFFFF) / 65535.f - 0.5f;
        px[I].r += n / 32; px[I].g += n / 64; px[I].b += n / 32;
    }
}

// ---- 输出 ----
static uint16_t to565(col_t c)
{
    int r = (int)lroundf(clampf(c.r, 0, 1) * 31), g = (int)lroundf(clampf(c.g, 0, 1) * 63), b = (int)lroundf(clampf(c.b, 0, 1) * 31);
    return (uint16_t)(r << 11 | g << 5 | b);
}

static void put32(FILE *f, uint32_t v) { uint8_t b[4] = {v >> 24, v >> 16, v >> 8, v}; fwrite(b, 1, 4, f); }
static void chunk(FILE *f, const char *t, const uint8_t *d, uint32_t n)
{
    put32(f, n); fwrite(t, 1, 4, f); if (n) fwrite(d, 1, n, f);
    uint32_t crc = crc32(0, (const Bytef *)t, 4); if (n) crc = crc32(crc, d, n); put32(f, crc);
}
static void write_png(const char *path, const uint16_t *v)
{
    size_t n = (size_t)W * (1 + W * 3);
    uint8_t *raw = malloc(n), *p = raw;
    for (int y = 0; y < W; y++) {
        *p++ = 0;
        for (int x = 0; x < W; x++) {
            uint16_t c = v[I];
            uint8_t r = c >> 11, g = (c >> 5) & 63, b = c & 31;
            *p++ = r << 3 | r >> 2; *p++ = g << 2 | g >> 4; *p++ = b << 3 | b >> 2;
        }
    }
    uLongf zn = compressBound(n);
    uint8_t *z = malloc(zn);
    compress2(z, &zn, raw, n, 6);
    FILE *f = fopen(path, "wb");
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    uint8_t ih[13] = {0, 0, W >> 8, W & 255, 0, 0, W >> 8, W & 255, 8, 2, 0, 0, 0};
    chunk(f, "IHDR", ih, 13); chunk(f, "IDAT", z, zn); chunk(f, "IEND", NULL, 0);
    fclose(f); free(raw); free(z);
}

static const char *g_out, *g_png;

static void emit(const char *name)
{
    clip_circle();
    dither();
    static uint16_t v[W * W];
    EACH v[I] = to565(px[I]);
    char path[512];
    snprintf(path, sizeof path, "%s/%s.c", g_out, name);
    FILE *f = fopen(path, "w");
    if (!f) { perror(path); exit(1); }
    fprintf(f, "// 由 tools/gen_bg.sh 生成，不要手改。%d×%d RGB565。\n#include \"lvgl.h\"\n\n", W, W);
    fprintf(f, "static const LV_ATTRIBUTE_LARGE_CONST uint8_t %s_map[] = {\n", name);
    for (int i = 0; i < W * W; i++) {
        fprintf(f, "0x%02x,0x%02x,", v[i] & 255, v[i] >> 8);
        if (i % 16 == 15) fputc('\n', f);
    }
    fprintf(f, "\n};\n\nconst lv_image_dsc_t %s = {\n", name);
    fprintf(f, "    .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = %d, .h = %d, .stride = %d},\n", W, W, W * 2);
    fprintf(f, "    .data_size = sizeof(%s_map),\n    .data = %s_map,\n};\n", name, name);
    fclose(f);
    if (g_png) { snprintf(path, sizeof path, "%s/%s.png", g_png, name); write_png(path, v); }
    printf("%s\n", name);
}

// =================== 各表盘的底图 ===================

// 自行车 grid：OpenRide 白天方向 C。白纸底、浅暖灰分隔线；外圈是速度环（0–60 km/h，
// 区间色 Z2 蓝 → Z3 绿 → Z4 黄 → Z5 红渐变，表盘用深色盖住还没到的部分）
static col_t zone_grad(float t, float rr)
{
    (void)rr;
    static const uint32_t z[] = {0x74A8FF, 0x80D693, 0xFFE24D, 0xFF8A00, 0xFF6F8A};
    float f = t * 4; int i = (int)f; if (i > 3) i = 3;
    return mixc(hex(z[i]), hex(z[i + 1]), f - i);
}
static col_t g_flat;
static col_t flat(float t, float rr) { (void)t; (void)rr; return g_flat; }

static void bg_bike_grid(void)
{
    radial(hex(0xFFFFFF), hex(0xF1EEE8), 233);
    // 速度环：外圈一道深色底，环本体是区间渐变，内沿一道浅阴影
    g_flat = hex(0x2B2F35);
    ring(GRID_RIM_R - GRID_RIM_W - 6, 234, 0, 360, flat, 1);
    ring(GRID_RIM_R - GRID_RIM_W, GRID_RIM_R, GRID_RIM_A0, GRID_RIM_SW, zone_grad, 1);
    // 环底部缺口里的细刻度（每 10 km/h）
    ticks(GRID_RIM_R - GRID_RIM_W - 8, GRID_RIM_A0, GRID_RIM_SW, 12, 2, 5, 9, 1.5f, 2.5f, hex(0x9AA0A8), hex(0x545A62));
    // 内沿阴影，让白色内盘像压在环下面
    EACH { float d = hypotf(FX - C, FY - C); if (d < GRID_R + 1) blend(I, hex(0x000000), 0.10f * sstep(GRID_R - 14, GRID_R, d)); }
    // 分隔线
    col_t ln = hex(0xC9C4BB);
    float h1 = sqrtf(GRID_R * GRID_R - (GRID_Y1 - C) * (GRID_Y1 - C)), h2 = sqrtf(GRID_R * GRID_R - (GRID_Y2 - C) * (GRID_Y2 - C));
    line(C - h1 + 6, GRID_Y1, C + h1 - 6, GRID_Y1, 2, ln, 1);
    line(C - h2 + 6, GRID_Y2, C + h2 - 6, GRID_Y2, 2, ln, 1);
    line(C, GRID_Y1 + 10, C, GRID_Y2 - 10, 2, ln, 1);
    line(C, GRID_Y2 + 10, C, 404, 2, ln, 1);
    // 速度格左侧一道橙色细条（OpenRide 数据页左侧的光边色条，这里表示「当前主数据」）
    rrect_v(C - 70, GRID_Y1 - 8, C + 70, GRID_Y1 - 4, 2, hex(0xFF9A1F), hex(0xFF7A00), 1);
}

// 自行车 cards：白天数据格（grid）的深色版。版面、格线、速度环和 grid 一样，
// 底色换成深石板，格线换成深灰；区间色不铺整格，由表盘在格子底下画一道下划线
static void bg_bike_cards(void)
{
    radial(hex(0x141920), hex(0x0A0C0F), 233);
    g_flat = hex(0x1E2329);
    ring(GRID_RIM_R - GRID_RIM_W - 6, 234, 0, 360, flat, 1);
    ring(GRID_RIM_R - GRID_RIM_W, GRID_RIM_R, GRID_RIM_A0, GRID_RIM_SW, zone_grad, 1);
    ticks(GRID_RIM_R - GRID_RIM_W - 8, GRID_RIM_A0, GRID_RIM_SW, 12, 2, 5, 9, 1.5f, 2.5f, hex(0x3A434C), hex(0x8D97A1));
    // 内沿一圈暗边，让内盘像压在环下面
    EACH { float d = hypotf(FX - C, FY - C); if (d < GRID_R + 1) blend(I, hex(0x000000), 0.35f * sstep(GRID_R - 14, GRID_R, d)); }
    col_t ln = hex(0x2E3740);
    float h1 = sqrtf(GRID_R * GRID_R - (GRID_Y1 - C) * (GRID_Y1 - C)), h2 = sqrtf(GRID_R * GRID_R - (GRID_Y2 - C) * (GRID_Y2 - C));
    line(C - h1 + 6, GRID_Y1, C + h1 - 6, GRID_Y1, 2, ln, 1);
    line(C - h2 + 6, GRID_Y2, C + h2 - 6, GRID_Y2, 2, ln, 1);
    line(C, GRID_Y1 + 10, C, GRID_Y2 - 10, 2, ln, 1);
    line(C, GRID_Y2 + 10, C, 404, 2, ln, 1);
}

// 自行车 turn：OpenRide 白天转向卡。上半块整块导航橙（上亮下深 + 斜向高光 + 下沿投影），
// 下半白底两格，最下一行骑行时间
static void bg_bike_turn(void)
{
    radial(hex(0xFFFFFF), hex(0xF1EEE8), 233);
    shadow(-20, -20, W + 20, TURN_Y, 0, 14, hex(0x000000), 0.28f);
    rrect_v(-20, -20, W + 20, TURN_Y, 0, hex(0xFFA22E), hex(0xFF7A00), 1);
    // 斜向高光
    EACH {
        if (FY > TURN_Y) continue;
        float k = (FX * 0.45f + FY) - 150;
        add(I, hex(0xFFFFFF), 0.10f * expf(-k * k / (2 * 60 * 60)));
    }
    // 左边箭头区域一块略深的圆角底
    rrect_v(52, 92, 178, 218, 26, hex(0xF27400), hex(0xE86A00), 0.55f);
    col_t ln = hex(0xC9C4BB);
    line(C, TURN_Y + 18, C, TURN_Y2 - 8, 2, ln, 1);
    float h = sqrtf(233.f * 233 - (TURN_Y2 - C) * (TURN_Y2 - C));
    line(C - h + 30, TURN_Y2, C + h - 30, TURN_Y2, 2, ln, 1);
}

// 自行车 trip：OpenRide 骑行结束页的列表。白底，标题栏深色，行间浅线，左侧每行一个区间色小条
static void bg_bike_trip(void)
{
    radial(hex(0xFFFFFF), hex(0xF1EEE8), 233);
    rrect_v(-10, -10, W + 10, TRIP_Y0 - 8, 0, hex(0x1E2329), hex(0x141414), 1);
    shadow(-10, -10, W + 10, TRIP_Y0 - 8, 0, 8, hex(0x000000), 0.25f);
    rrect_v(-10, -10, W + 10, TRIP_Y0 - 8, 0, hex(0x1E2329), hex(0x141414), 1);
    line(C - 60, TRIP_Y0 - 9, C + 60, TRIP_Y0 - 9, 3, hex(0xFF8A00), 1);
    static const uint32_t z[TRIP_N] = {0x74A8FF, 0x80D693, 0xFFE24D, 0xFF6F8A, 0xD2C2FF};
    for (int i = 0; i < TRIP_N; i++) {
        float y0 = TRIP_Y0 + i * TRIP_ROW, y1 = y0 + TRIP_ROW, yy = fabsf(y0 - C) > fabsf(y1 - C) ? y0 : y1;
        float h = sqrtf(233.f * 233 - (yy - C) * (yy - C));
        if (i % 2) rrect_v(C - h, y0, C + h, y1, 0, hex(0xF6F4F0), hex(0xF6F4F0), 1);
        rrect_v(C - h + 14, y0 + 14, C - h + 20, y1 - 14, 3, hex(z[i]), hex(z[i]), 1);
        if (i) line(C - h + 10, y0, C + h - 10, y0, 1.5f, hex(0xC9C4BB), 1);
    }
}

// 汽车 ring：外沿一道红色发光细环，白色刻度圈，粗红色环带网纹和管状明暗，
// 环上刻深色短竖线；中心黑底，里面一圈极暗的同心圆
static col_t red_ring(float t, float rr)
{
    (void)t;
    float tube = 1 - powf(fabsf(rr - 0.5f) * 2, 2);       // 中间亮两边暗
    col_t c = mixc(hex(0x8E0F16), hex(0xF0303A), 0.35f + 0.65f * tube);
    return c;
}
static void bg_car_ring(void)
{
    radial(hex(0x0C0C0E), hex(0x050505), 233);
    glow_ring(229, 3.5f, hex(0xFF2A2A), 0.9f);
    g_flat = hex(0xFF3B3B);
    ring(227, 230, 0, 360, flat, 1);
    ticks(222, 0, 360, 72, 6, 7, 16, 2, 3.5f, hex(0xBBBBBB), hex(0xFFFFFF));
    ring(RING_R0, RING_R1, 0, 360, red_ring, 1);
    // 网纹：两组斜线
    EACH {
        float d = hypotf(FX - C, FY - C);
        if (d < RING_R0 || d > RING_R1) continue;
        float u = fmodf(FX + FY, 5), v = fmodf(FX - FY + 1000, 5);
        if (u < 1 || v < 1) blend(I, hex(0x000000), 0.12f);
    }
    // 环上每 10 km/h 一道深色短竖线（数字由表盘叠）
    ticks(RING_R1 - 4, RING_A0, RING_SW, 24, 4, 7, 12, 2, 2.5f, hex(0x6A0A10), hex(0x4A0508));
    // 环内外沿细黑线
    EACH {
        float d = hypotf(FX - C, FY - C);
        if (d < RING_R0) blend(I, hex(0x000000), 0.6f * sstep(RING_R0 - 18, RING_R0, d));
    }
    // 转速弧的暗底槽
    g_flat = hex(0x1A1A1A);
    ring(RING_ARC_R - RING_ARC_W, RING_ARC_R, RING_ARC_A0, RING_ARC_SW, flat, 1);
}

// 汽车 lcd：复古 LCD 绿。黑底中心微绿；三栏框是青绿描边；下方像素小车和虚线车道；底部描边胶囊
static void pixel_car(float ox, float oy, float s)
{
    // 26×8 像素小车（侧面），1 = 车身，2 = 车窗，3 = 车灯，4 = 轮子，5 = 尾焰
    static const char *art[] = {
        "..........22222222........",
        "........2222222222222.....",
        "..55.111111111111111111...",
        "5555111111111111111111113.",
        "..55.111111111111111111113",
        "......444..........444....",
        ".....44444........44444...",
        "......444..........444....",
    };
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 26; c++) {
            char ch = art[r][c];
            if (ch == '.') continue;
            uint32_t col = ch == '1' ? 0xE8F0F0 : ch == '2' ? 0x6FD3E0 : ch == '3' ? 0xFFE08A : ch == '4' ? 0x9AA3AA : 0xFF9A3C;
            rrect_v(ox + c * s, oy + r * s, ox + (c + 1) * s - 0.5f, oy + (r + 1) * s - 0.5f, 0, hex(col), hex(col), 1);
        }
}
static void bg_car_lcd(void)
{
    radial(hex(0x0B1A12), hex(0x020403), 233);
    // 三栏框
    shadow(LCD_BOX_X0, LCD_BOX_Y0, LCD_BOX_X1, LCD_BOX_Y1, 10, 14, hex(0x2EE6A8), 0.10f);
    rrect_v(LCD_BOX_X0, LCD_BOX_Y0, LCD_BOX_X1, LCD_BOX_Y1, 10, hex(0x061510), hex(0x03100B), 1);
    rrect_stroke(LCD_BOX_X0, LCD_BOX_Y0, LCD_BOX_X1, LCD_BOX_Y1, 10, 2, hex(0x2EC9A0), 1);
    line(LCD_BOX_D1, LCD_BOX_Y0 + 12, LCD_BOX_D1, LCD_BOX_Y1 - 12, 2, hex(0x1E7F68), 1);
    line(LCD_BOX_D2, LCD_BOX_Y0 + 12, LCD_BOX_D2, LCD_BOX_Y1 - 12, 2, hex(0x1E7F68), 1);
    // 小车和车道虚线
    pixel_car(C - 26 * 4.f / 2 + 16, 330, 4);
    for (int i = 0; i < 7; i++) {
        float x = 120 + i * 34;
        rrect_v(x, 374, x + 18, 377, 1, hex(0x1E9F7A), hex(0x1E9F7A), 1);
    }
    for (int i = 0; i < 3; i++) rrect_v(130 + i * 16, 340 + (i % 2) * 8, 142 + i * 16, 342 + (i % 2) * 8, 1, hex(0x2EC9A0), hex(0x2EC9A0), 0.6f);
    // 底部胶囊
    rrect_v(C - 96, LCD_PILL_Y0, C + 96, LCD_PILL_Y1, 18, hex(0x08140F), hex(0x08140F), 1);
    rrect_stroke(C - 96, LCD_PILL_Y0, C + 96, LCD_PILL_Y1, 18, 1.5f, hex(0x2A4A3E), 1);
    line(C, LCD_PILL_Y0 + 9, C, LCD_PILL_Y1 - 9, 1.5f, hex(0x2A4A3E), 1);
    // 油门条底槽（ride_state 没有油门，先留位置）
    for (int i = 0; i < 8; i++) rrect_v(C - 30 + i * 9, 100, C - 24 + i * 9, 106, 1, hex(0x173326), hex(0x173326), 1);
}

// 汽车 split：诱导条。上部深蓝灰渐变，车速弧（蓝 → 青 → 白），弧外刻度；下部诱导区深色，顶边一道蓝色发光线
static col_t blue_grad(float t, float rr)
{
    col_t c = mixc(hex(0x1E5BFF), hex(0x3DD8FF), sstep(0, 0.7f, t));
    c = mixc(c, hex(0xE8FBFF), sstep(0.75f, 1, t));
    return mixc(c, hex(0xFFFFFF), 0.18f * (1 - fabsf(rr - 0.5f) * 2));
}
static void bg_car_split(void)
{
    EACH px[I] = mixc(hex(0x1B2330), hex(0x0B0F14), sstep(0, SPLIT_Y, FY));
    // 上部一点点径向亮
    EACH { float d = hypotf(FX - C, FY - 150); add(I, hex(0x3DA5FF), 0.06f * (1 - sstep(0, 180, d))); }
    ring(SPLIT_ARC_R - SPLIT_ARC_W, SPLIT_ARC_R, SPLIT_ARC_A0, SPLIT_ARC_SW, blue_grad, 1);
    ticks(SPLIT_ARC_R - SPLIT_ARC_W - 4, SPLIT_ARC_A0, SPLIT_ARC_SW, 16, 4, 5, 10, 1.5f, 2.5f, hex(0x4A5A6E), hex(0xAFC4DA));
    // 诱导区
    for (int y = SPLIT_Y; y < W; y++)
        for (int x = 0; x < W; x++) px[I] = mixc(hex(0x15181C), hex(0x0A0B0D), sstep(SPLIT_Y, W, FY));
    EACH { float d = FY - SPLIT_Y; if (d > -30 && d < 30) add(I, hex(0x3DA5FF), 0.35f * expf(-d * d / (2 * 6 * 6))); }
    line(0, SPLIT_Y + 1, W, SPLIT_Y + 1, 3, hex(0x3DA5FF), 1);
    // 箭头位置一块圆角底
    rrect_v(92, SPLIT_Y + 18, 196, SPLIT_Y + 122, 22, hex(0x20262E), hex(0x171B21), 1);
}

int main(int argc, char **argv)
{
    g_out = argc > 1 ? argv[1] : ".";
    g_png = argc > 2 ? argv[2] : NULL;
    bg_bike_grid(); emit("bg_bike_grid");
    bg_bike_cards(); emit("bg_bike_cards");
    bg_bike_turn(); emit("bg_bike_turn");
    bg_bike_trip(); emit("bg_bike_trip");
    bg_car_ring(); emit("bg_car_ring");
    bg_car_lcd(); emit("bg_car_lcd");
    bg_car_split(); emit("bg_car_split");
    return 0;
}
