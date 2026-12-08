// 在电脑上把每个表盘按几组典型数据渲染成 466×466 PNG（圆外涂黑），交付前看效果用。
// 用法见 tools/preview.sh。输出：<目录>/<模式序号>_<表盘序号>_<表盘名>_<场景>.png
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <math.h>
#include <zlib.h>
#include "lvgl.h"
#include "app.h"
#include "uk.h"
#include "ble.h"
#include "panel.h"
#include "phone_apply.h"
#include "s3ext.h"
#include "speed_hist.h"
#include "menu.h"
#include "autopage.h"
#include "climb_view.h"
#include "ride_model.h"
#include "speed.h"
#include "thumb.h"
#include "dial_codes.h"
#include "fx.h"
#include "mode.h"
#include "esp_timer.h"
#include <ctype.h>
#include <stdarg.h>
#include <unistd.h>

#define W UK_W

static uint16_t s_fb[W * W];
static uint32_t s_tick;
extern ride_state_t preview_ride;
extern struct tm preview_now;                 // sys_mock.c：sys_clock() 返回它
extern const struct tm preview_now_default;   // 2026-12-07 星期一 12:34:00

static uint32_t tick_cb(void) { return s_tick; }

static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px)
{
    const uint16_t *src = (const uint16_t *)px;
    for (int y = a->y1; y <= a->y2; y++)
        for (int x = a->x1; x <= a->x2; x++) s_fb[y * W + x] = *src++;
    lv_display_flush_ready(d);
}

// ---- 最小 PNG 写入（RGB，zlib 压缩） ----
static void put32(FILE *f, uint32_t v)
{
    uint8_t b[4] = {v >> 24, v >> 16, v >> 8, v};
    fwrite(b, 1, 4, f);
}

static void chunk(FILE *f, const char *type, const uint8_t *data, uint32_t len)
{
    put32(f, len);
    fwrite(type, 1, 4, f);
    if (len) fwrite(data, 1, len, f);
    uint32_t crc = crc32(0, (const Bytef *)type, 4);
    if (len) crc = crc32(crc, data, len);
    put32(f, crc);
}

static void write_png(const char *path)
{
    size_t raw_len = (size_t)W * (1 + W * 3);
    uint8_t *raw = malloc(raw_len);
    uint8_t *p = raw;
    for (int y = 0; y < W; y++) {
        *p++ = 0;
        for (int x = 0; x < W; x++) {
            float dx = x + 0.5f - W / 2.0f, dy = y + 0.5f - W / 2.0f;
            uint16_t c = dx * dx + dy * dy > (W / 2.0f) * (W / 2.0f) ? 0 : s_fb[y * W + x];
            uint8_t r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
            *p++ = (r << 3) | (r >> 2);
            *p++ = (g << 2) | (g >> 4);
            *p++ = (b << 3) | (b >> 2);
        }
    }
    uLongf zlen = compressBound(raw_len);
    uint8_t *z = malloc(zlen);
    compress2(z, &zlen, raw, raw_len, 6);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    uint8_t ihdr[13] = {0, 0, W >> 8, W & 0xFF, 0, 0, W >> 8, W & 0xFF, 8, 2, 0, 0, 0};
    chunk(f, "IHDR", ihdr, 13);
    chunk(f, "IDAT", z, zlen);
    chunk(f, "IEND", NULL, 0);
    fclose(f);
    free(raw);
    free(z);
}

// ---- 场景 ----
// OBD 各项都读到了（obd.c 按 PID 分别置 has_*）。车不支持某项时对应 has_ 为 false，表盘显示「--」，见 obd_part 场景
#define OBD_HAS .has_rpm = true, .has_coolant = true, .has_batt_v = true
typedef struct {
    const char *name;
    ride_state_t s;
    const ride_state_t *before;   // 先喂这一帧（例如先连上再断开，才会显示 LINK LOST）
    const char *dial;             // 只给这个表盘渲染；NULL = 所有主表盘（侧页不渲染）
    int taps;                     // 渲染前在屏幕中心点几下（天气页轮换）
    const char *img[MN_IMG_SLOTS];  // 各图片栏的文字，预览时渲染成 4 位灰度位图（模拟手机发来的 'B'）
    // 覆盖 sys_clock：set 时换时分秒；mday 非 0 时换日期（2026 年 12 月），星期跟着日期算；
    // wday 1–7 = 星期一…星期日，强制指定星期（0 = 跟日期）。都不设 = 2026-12-07 星期一 12:34:00
    struct { bool set; int h, m, s; int mday, wday; } clock;
    int hist_min;                 // 车速历史喂数：先按 5 秒一帧喂这么多分钟的起伏车速（以 s.speed_kmh 为基准），0 = 不喂
    int tap_x, tap_y;             // taps 点在哪（都 0 = 屏幕中心）
    bool demo_route;              // 渲染前喂一条示例路线（feed_demo_route），渲染后清掉地图
} scene_t;

// ---- 固件函数的替身（表盘会调到）----
static const scene_t *s_scene;

bool ble_phone_send(const char *msg) { (void)msg; return true; }

// 表盘请求打开选择页（固件在 app.c）：预览里只记下来，场景渲染后打印
static int s_req_picker = -2;   // -2 = 没请求
void app_request_picker(int mode) { s_req_picker = mode; }
void app_request_home(void) {}

void ride_state_update(void (*fn)(ride_state_t *s, void *ctx), void *ctx)
{
    ride_state_t dummy = {0};
    fn(&dummy, ctx);
}

// 车速历史（固件在 ride_state.c，蓝牙每秒写）：预览里每个场景开始前清空，喂数场景由 feed_history 写
static speed_hist_t s_hist;
void ride_hist_get(speed_hist_t *out) { *out = s_hist; }
speed_hist_t *ride_hist_locked(void) { return &s_hist; }

// 地图（固件在 ride_state.c，带锁、放 PSRAM）：预览不加锁，--replay 喂日志里的 [M 2/3 ...] 载荷，场景里一直是空的
static mn_map_t s_map;
void *ride_map_alloc(size_t n) { return malloc(n); }
void ride_map_free(void *p) { free(p); }
const mn_map_t *ride_map_lock(void) { return &s_map; }
void ride_map_unlock(void) {}
bool ride_map_feed(uint8_t type, const uint8_t *p, size_t n)
{
    if (type == 5) {   // 全彩帧：同固件 ride_state.c 的校验和解码，收到时刻记 uk_now_ms（--replay 按日志时间推进）
        mapfc_head_t h;
        if (!mapfc_head(p, n, &h) || !mapfc_inflate(&h, NULL)) return false;
        if (!mapfc_classy(h.fmt)) {   // fmt 1：一帧，原地解，不留上一帧
            mapfc_free(&s_map.fc_old, ride_map_free);
            bool ok = mapfc_store(&s_map.fc, &h, uk_now_ms, ride_map_alloc, ride_map_free);
            s_map.seq++;
            return ok;
        }
        // fmt 2、3：上一帧的缓冲拿来解新帧，换上后现在这帧降为上一帧（A8）
        mapfc_t tmp = {.px = s_map.fc_old.px, .cap = s_map.fc_old.cap};
        memset(&s_map.fc_old, 0, sizeof s_map.fc_old);
        if (!mapfc_store(&tmp, &h, uk_now_ms, ride_map_alloc, ride_map_free)) {
            free(tmp.px);
            return false;
        }
        tmp.seq = s_map.fc.seq + 1;
        mapfc_push(&s_map.fc, &s_map.fc_old, &tmp, ride_map_free);
        s_map.seq++;
        return true;
    }
    mn_map_t part = {0};
    mn_raster_t r;
    if (type == 3 && !mapfc_hold_keep4(&s_map.hold) && motonav_raster_head(p, n, &r) && motonav_raster_decode(&r, NULL)) {
        free(s_map.px);   // 四色底图放掉了（A4）：只记头
        s_map.px = NULL;
        r.rle = NULL;
        r.rle_n = 0;
        s_map.r = r;
        s_map.have = true;
        s_map.seq++;
        return true;
    }
    if (!motonav_map_build(&part, type, p, n, ride_map_alloc)) return false;
    motonav_map_swap(&s_map, &part, type);
    if (type == 3) mapfc_hold_got4(&s_map.hold);
    motonav_map_free(&part, ride_map_free);
    return true;
}

// 四色底图放掉、要回来（A4），上一帧放掉（A8）：同固件 ride_state.c。G,MR 记个数，--replay 结束时打出来
static int s_map_asks, s_map_releases;
void ride_map_fc_tick(int64_t now_ms, bool fc_ok, bool cls, bool drop_old)
{
    int act = mapfc_hold_step(&s_map.hold, fc_ok, cls, s_map.px != NULL, now_ms);
    if (act == MAPFC_HOLD_RELEASE && s_map.px) {
        free(s_map.px);
        s_map.px = NULL;
        s_map_releases++;
    }
    if (act == MAPFC_HOLD_ASK) s_map_asks++;
    if (drop_old) mapfc_free(&s_map.fc_old, ride_map_free);
}

// 地图表盘回报的 G,MS（固件在 s3link.c 发给手机）：预览记下最后一条，--replay 结束时打出来
static char s_mapstyle[160] = "G,MS,0";

// 全彩地图场景里放日志时不打过程（rp_printf），放完收拾干净
static bool s_rp_quiet;
static void rp_printf(const char *fmt, ...)
{
    if (s_rp_quiet) return;
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

// 地图清空（四色、路线、全彩两帧、让位状态、G,MS 记录）
static void map_reset(void)
{
    motonav_map_free(&s_map, ride_map_free);
    mapfc_free(&s_map.fc, ride_map_free);
    mapfc_free(&s_map.fc_old, ride_map_free);
    memset(&s_map, 0, sizeof s_map);
    s_map_asks = s_map_releases = 0;
    snprintf(s_mapstyle, sizeof s_mapstyle, "G,MS,0");
}

// 示例路线（坐标系 1）：从 (0,-100) 向北到 (0,200) 的路口，右转向东到目的地 (300,200)。
// 车在 (0,0)：路口在正北 200 m，目的地在东北
static void feed_demo_route(void)
{
    static const int16_t d[3][2] = {{0, 100}, {0, 200}, {300, 0}};
    uint8_t b[12 + 3 * 4];
    uint16_t frame = 1, n = 4;
    int32_t x0 = 0, y0 = -100;
    memcpy(b, &frame, 2);
    memcpy(b + 2, &x0, 4);
    memcpy(b + 6, &y0, 4);
    memcpy(b + 10, &n, 2);
    memcpy(b + 12, d, sizeof d);
    map_reset();
    ride_map_feed(2, b, sizeof b);
}
void s3link_report_mapstyle(const char *line) { snprintf(s_mapstyle, sizeof s_mapstyle, "%s", line); }

// 场景的最后一帧：有车速就记一个样本（固件每秒那拍同样记）
static void hist_sample(const ride_state_t *s)
{
    if (s->speed_src != SPD_NONE) speed_hist_add(&s_hist, s->speed_kmh, uk_now_ms);
}

// 手机 App 渲染各栏用的字号（MotoNav 协议 2.14 节）
// 12、13 是 S3 扩展的通知标题、正文（docs/phone-app-design.md 6.3：26→18、22→18，取最大号），14、15 保留
static const int IMG_PX[MN_IMG_SLOTS] = {26, 19, 40, 24, 24, 32, 24, 24, 24, 24, 20, 20, 26, 22, 20, 20};

// --replay 时各栏的文字（日志里 'B' 摘要带的），没有场景时 ride_img_get 用它
static char *s_rimg[MN_IMG_SLOTS];

static lv_font_t *ttf(int px)
{
    static lv_font_t *cache[64];
    static void *data;
    static size_t size;
    if (!data) {
        FILE *f = fopen("/System/Library/Fonts/Supplemental/Arial Unicode.ttf", "rb");
        if (!f) return NULL;
        fseek(f, 0, SEEK_END);
        size = ftell(f);
        fseek(f, 0, SEEK_SET);
        data = malloc(size);
        fread(data, 1, size, f);
        fclose(f);
    }
    if (!cache[px]) cache[px] = lv_tiny_ttf_create_data(data, size, px);
    return cache[px];
}

bool ride_img_get(int slot, uint8_t *dst, uint16_t *w, uint8_t *h)
{
    const char *txt = s_scene ? s_scene->img[slot] : s_rimg[slot];
    int px = IMG_PX[slot];
    lv_font_t *f = txt ? ttf(px) : NULL;
    if (!f) return false;
    lv_point_t sz;
    lv_text_get_size(&sz, txt, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int iw = sz.x + 4, ih = sz.y;
    while (((iw + 1) / 2) * ih > MN_IMG_MAX) iw--;
    static uint8_t buf[512 * 128 * 4];
    lv_obj_t *cv = lv_canvas_create(lv_layer_top());
    lv_canvas_set_buffer(cv, buf, iw, ih, LV_COLOR_FORMAT_ARGB8888);
    lv_canvas_fill_bg(cv, lv_color_black(), LV_OPA_TRANSP);
    lv_layer_t layer;
    lv_canvas_init_layer(cv, &layer);
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = f;
    d.color = lv_color_white();
    d.text = txt;
    lv_area_t a = {2, 0, iw - 1, ih - 1};
    lv_draw_label(&layer, &d, &a);
    lv_canvas_finish_layer(cv, &layer);
    memset(dst, 0, ((iw + 1) / 2) * ih);
    for (int y = 0; y < ih; y++)
        for (int x = 0; x < iw; x++) {
            uint8_t v = buf[(y * iw + x) * 4 + 3] >> 4;   // alpha → 4 位
            dst[y * ((iw + 1) / 2) + x / 2] |= x & 1 ? v : v << 4;
        }
    lv_obj_delete(cv);
    *w = iw;
    *h = ih;
    return true;
}

#define NOW 100000
static const ride_state_t connected = {.phone_connected = true, .phone_msg_ms = NOW};

#define NAVX(dir, m, ang, kmh) .phone_connected = true, .phone_msg_ms = NOW, .nav_active = true, .nav_dir = dir, \
    .nav_dist_m = m, .nav_has_angle = (ang) != 0, .nav_angle = ang, .speed_kmh = kmh, .speed_src = SPD_PHONE, \
    .prog_on = true, .light_dist_m = -1
// 行程：剩余、到达 HHMM、红绿灯数，整条路线长 total（已走 = total - 剩余）
#define TRIP(rm, eta, lt, total) .trip_on = true, .trip_remain_m = rm, .trip_eta = eta, .trip_lights = lt, \
    .prog = {.done_m = (total) - (rm), .last_rm = rm, .base_m = 0}
#define WX_HOURLY .phone_connected = true, .phone_msg_ms = NOW, .wx_have = true, .wx_ms = NOW, \
    .wx = {11, 20, "20:46", true, 5, {{21, 11, 21, 0}, {22, 11, 21, 10}, {23, 11, 20, 0}, {0, 11, 20, 0}, {1, 11, 19, 30}}}
#define WX_EXTRA(na) .wx_extra = true, .wx2 = {.aqi = 42, .alerts = na, .level = 3, .alert_tag = 1, .rain_n = 24, \
    .rain = {0, 0, 5, 12, 30, 45, 60, 40, 25, 10, 5, 0, 0, 0, 2, 8, 15, 20, 18, 10, 4, 0, -1, -1}}

#define NAV(dir, m, ang, kmh) {.phone_connected = true, .phone_msg_ms = NOW, .nav_active = true, .nav_dir = dir, \
    .nav_dist_m = m, .nav_has_angle = (ang) != 0, .nav_angle = ang, .speed_kmh = kmh, .speed_src = SPD_PHONE, \
    .light_dist_m = -1}

// 小弧统一场景的 before：刚换到「右转 800 m」这个路口
static const ride_state_t arcs_r800 = {NAVX('R', 800, 0, 45), TRIP(8400, 1542, 3, 20000), .has_lean = true, .lean_deg = 15};

static const scene_t moto[] = {
    {"nolink", {0}},
    {"ready", {.phone_connected = true, .phone_msg_ms = NOW}},
    {"lost", {0}, &connected},
    {"cruise", {.phone_connected = true, .phone_msg_ms = NOW, .speed_kmh = 42, .speed_src = SPD_PHONE}},
    {"far_R800", NAV('R', 800, 87, 56)},
    {"mid_L320", NAV('L', 320, -128, 38)},
    {"near_SR60", NAV('r', 60, 0, 24)},
    {"straight_S1500", NAV('S', 1500, 0, 72)},
    {"uturn_U150", NAV('U', 150, 0, 18)},
    // 右掉头（U 带正角度）、环岛右转出口（#SC,1,90，方向码照发 R）
    {"uturn_UR150", NAV('U', 150, 180, 18)},
    {"ring_R150", {NAVX('R', 150, 0, 26), .nav_ring = 1, .nav_ring_has_exit = true, .nav_ring_exit = 90}},
    {"arrive", NAV('A', 0, 0, 0)},
    // cockpit 用：照参考图的状态（右转 1.2 km、88 km/h、电量 78%），带行程
    {"cockpit_ref", {NAVX('R', 1200, 0, 88), TRIP(12300, 1925, 4, 20000), .sys_batt = true, .sys_batt_pct = 78, .pos_ok = true, .pos_frame = 1}, .dial = "cockpit", .demo_route = true},
    {"stale", {.phone_connected = true, .phone_msg_ms = NOW - 8000, .nav_active = true, .nav_dir = 'L',
               .nav_dist_m = 210, .speed_kmh = 33, .speed_src = SPD_PHONE}},
    // 导航附加：车道、测速牌、路名、行程行、红绿灯、行程环（远处转弯，环是行程进度 + 路况）
    {"bear_SL320", {NAVX('l', 320, 0, 38), TRIP(8400, 1542, 3, 20000)}},   // 靠左行驶，带剩余里程
    {"extras_far_R900", {NAVX('R', 900, 0, 48), .cam_limit = 60, .cam_limit_dist_m = 280,
                          .lanes = {4, {1, 0, 0, 3}, {0xF, 0, 0, 0xF}}, TRIP(12300, 1925, 8, 16000),
                          .light_dist_m = 140, .traf = {2, {{2000, 4500, 2}, {9000, 12000, 3}}}},
     .img = {"进入 世纪大道"}},
    // 超速、重新规划、GPS 弱、前方电子眼（500 m 内转弯，外圈是倒计时环）
    {"over_hints_L180", {NAVX('L', 180, -100, 76), .cam_limit = 60, .cam_limit_dist_m = 90,
                          .reroute_ms = NOW - 1000, .gps_weak = true, TRIP(5400, 1432, 3, 9000),
                          .pos_ok = true, .pos_frame = 4097, .pos_hdg = 0,
                          .cams = {.n = 2, .frame = 4097, .cam = {{20, 260, 60, 2}, {-400, 0, 0, 0}}}},
     .img = {"沿 中山北路 直行"}},
    // 直行：外圈行程环带严重拥堵；更快路线提示；道路安全提示图标
    {"straight_traffic", {NAVX('S', 2400, 0, 64), TRIP(48000, 2310, 21, 70000), .faster_min = 4,
                          .faster_ms = NOW - 3000, .traf = {3, {{25000, 27000, 2}, {27000, 29500, 4}, {40000, 43000, 3}}},
                          .pos_ok = true, .pos_frame = 4097, .pos_hdg = 90,
                          .cams = {.n = 1, .frame = 4097, .cam = {{450, 30, 0, 17}}}},
     .img = {"沿 G15 沈海高速 直行"}},
    {"arrive_stats", {NAVX('A', 0, 0, 0), .arrive_ms = NOW - 5000, .stat_m = 70600, .stat_min = 83,
                      .stat_max_kmh = 96, .stat_ms = NOW - 5200}},
    {"arrive_typing", {NAVX('A', 0, 0, 0), .arrive_ms = NOW - 1500, .stat_m = 70600, .stat_min = 83,
                       .stat_max_kmh = 96, .stat_ms = NOW - 1700}},
    // 右转 190 m，五车道前两条可走，带行程（两个 moto 地图表盘共用）
    {"lanes_R190", {NAVX('R', 190, 0, 32), .lanes = {5, {1, 1, 0, 0, 0}, {1, 1, 0xF, 0xF, 0xF}}, TRIP(8400, 1542, 3, 20000)},
     .img = {"如意路"}},
    // 天气
    {"wx_nophone", {0}, .dial = "weather"},
    {"wx_loading", {.phone_connected = true, .phone_msg_ms = NOW}, .dial = "weather"},
    {"wx_hourly", {WX_HOURLY}, .dial = "weather", .img = {[3] = "示范区域 · 多云", [4] = "北风 0级 · 湿度 93%"}},
    {"wx_daily", {.phone_connected = true, .wx_have = true, .wx_ms = NOW,
                  .wx = {3, -5, "08:00", false, 4, {{0, 3, 2, -6}, {2, 6, 0, -8}, {3, 1, 4, -2}, {4, 0, 5, 1}}}},
     .dial = "weather", .img = {[3] = "示范区域 · 小雨", [4] = "东北风 3级 · 湿度 88%"}},
    {"wx_rain_air", {WX_HOURLY, WX_EXTRA(0)}, .dial = "weather", .taps = 1,
     .img = {[7] = "未来两小时有小雨", [8] = "AQI (CN) 42 · 优"}},
    {"wx_rain_none", {WX_HOURLY, .wx_extra = true, .wx2 = {.aqi = -1}}, .dial = "weather", .taps = 1,
     .img = {[7] = "未来两小时无降水"}},
    {"wx_alert", {WX_HOURLY, WX_EXTRA(1)}, .dial = "weather", .taps = 2,
     .img = {[9] = "大风黄色预警", [10] = "预计今天下午阵风可达 8 级", [11] = "减速慢行，远离广告牌"}},
    {"wx_no_alert", {WX_HOURLY, WX_EXTRA(0)}, .dial = "weather", .taps = 2, .img = {[9] = "当前位置暂无有效预警"}},
    // moto_weather 用：24 槽全零，AQI 42
    {"wx_rain_zero", {WX_HOURLY, .wx_extra = true, .wx2 = {.aqi = 42, .rain_n = 24}}, .dial = "weather", .taps = 1,
     .img = {[7] = "未来两小时无降水", [8] = "AQI (CN) 42 · 优"}},
    // 音乐
    {"music_paused", {.phone_connected = true, .phone_msg_ms = NOW, .music_have = true, .music_actions = 7},
     .dial = "music", .img = {[5] = "Where Is the Love", [6] = "Josh Vietti"}},
    {"music_playing_ack", {.phone_connected = true, .phone_msg_ms = NOW, .music_have = true, .music_playing = true,
                           .music_actions = 7, .music_ack = 3, .music_ack_ms = NOW - 500},
     .dial = "music", .img = {[5] = "晴天", [6] = "周杰伦"}},
    {"music_no_response", {.phone_connected = true, .phone_msg_ms = NOW, .music_have = true, .music_ack = 1,
                           .music_ack_ms = NOW - 3000}, .dial = "music", .img = {[5] = "晴天", [6] = "周杰伦"}},
    {"music_offline", {0}, .dial = "music"},
    // 车速历史：先喂 5 分钟起伏车速（中间有一段停车），最后一帧 42 km/h 截图
    {"history_5min", {.phone_connected = true, .phone_msg_ms = NOW, .speed_kmh = 42, .speed_src = SPD_PHONE},
     .dial = "history", .hist_min = 5},
    // 点底部「Back to menu」：不翻页，请求回选择页（预览打印 app_request_picker）
    {"back_tap", {.phone_connected = true, .phone_msg_ms = NOW, .speed_kmh = 42, .speed_src = SPD_PHONE},
     .dial = "history", .taps = 1, .tap_x = 233, .tap_y = 420},
    {"back_tap", {.phone_connected = true, .phone_msg_ms = NOW}, .dial = "cells", .taps = 1, .tap_x = 233, .tap_y = 400},
    // 点温度格上半（y 350）：不是热区，什么都不做
    {"temp_tap", {.phone_connected = true, .phone_msg_ms = NOW}, .dial = "cells", .taps = 1, .tap_x = 233, .tap_y = 350},
    // 雷达转向牌的固定方向（D3 O1）：协议能给出的各类各一个，右掉头是 U 带正角度，环岛是 #SC
    {"turn_S", NAV('S', 180, 0, 40), .dial = "radar"},
    {"turn_SL", NAV('l', 180, 0, 40), .dial = "radar"},
    {"turn_SR", NAV('r', 180, 0, 40), .dial = "radar"},
    {"turn_L", NAV('L', 180, 0, 40), .dial = "radar"},
    {"turn_R", NAV('R', 180, 0, 40), .dial = "radar"},
    {"turn_BL", NAV('L', 180, -135, 40), .dial = "radar"},
    {"turn_BR", NAV('R', 180, 135, 40), .dial = "radar"},
    {"turn_UL", NAV('U', 180, 0, 40), .dial = "radar"},
    {"turn_UR", NAV('U', 180, 180, 40), .dial = "radar"},
    {"ring_L", {NAVX('L', 180, 0, 40), .nav_ring = 1, .nav_ring_has_exit = true, .nav_ring_exit = -90}, .dial = "radar"},
    {"ring_S", {NAVX('S', 180, 0, 40), .nav_ring = 1, .nav_ring_has_exit = true, .nav_ring_exit = 0}, .dial = "radar"},
    {"ring_U", {NAVX('U', 180, 0, 40), .nav_ring = 1, .nav_ring_has_exit = true, .nav_ring_exit = -180}, .dial = "radar"},
    {"ring_any", {NAVX('r', 180, 0, 40), .nav_ring = 1}, .dial = "radar"},
    {"ring_cw_L", {NAVX('L', 180, 0, 40), .nav_ring = 2, .nav_ring_has_exit = true, .nav_ring_exit = -90}, .dial = "radar"},
    // 小弧统一（M04–M07）：左弧全程、上弧倾角、右弧离下个路口。先喂 before（右转 800 m，换到这个路口时的距离），
    // 再喂当前距离：刚换路口 800 m（圆点在下端）、走到一半 400 m、快到路口 40 m；最后一个不在导航（三个圆点停在正中、半透明）
#define ARCS4(d) \
    {"arcs_junc_new", {NAVX('R', 800, 0, 45), TRIP(8400, 1542, 3, 20000), .has_lean = true, .lean_deg = 15}, .dial = d}, \
    {"arcs_junc_half", {NAVX('R', 400, 0, 45), TRIP(8000, 1542, 3, 20000), .has_lean = true, .lean_deg = 15}, &arcs_r800, \
     .dial = d}, \
    {"arcs_junc_near", {NAVX('R', 40, 0, 30), TRIP(7640, 1542, 3, 20000), .has_lean = true, .lean_deg = -30}, &arcs_r800, \
     .dial = d}, \
    {"arcs_nonav", {.phone_connected = true, .phone_msg_ms = NOW, .speed_kmh = 42, .speed_src = SPD_PHONE}, .dial = d}
    ARCS4("lightmap"), ARCS4("darkmap"), ARCS4("wire"), ARCS4("eco"),
#undef ARCS4
    // 右转 620 m，5 条车道只推荐最右一条
    {"right_R620", {NAVX('R', 620, 0, 39), .lanes = {5, {1, 0, 0, 0, 3}, {0xF, 0xF, 0xF, 0xF, 3}}}, .dial = "wire"},
    // extras_far_R900 同状态，点一下换配色。配色存在静态变量里，这个场景必须是 wire 的最后一个
    {"wire_pal1", {NAVX('R', 900, 0, 48), .cam_limit = 60, .cam_limit_dist_m = 280,
                   .lanes = {4, {1, 0, 0, 3}, {0xF, 0, 0, 0xF}}, TRIP(12300, 1925, 8, 16000),
                   .light_dist_m = 140, .traf = {2, {{2000, 4500, 2}, {9000, 12000, 3}}}},
     .img = {"进入 世纪大道"}, .dial = "wire", .taps = 1},
    // bms：点一下切到浅色版，配色存在静态变量里，必须是 bms 的最后一个
    // hud（M17）：右弯中，横向 G -0.27（向左甩）、纵向 0.11、压弯 22°、电量 76%、航向 35°
    {"hud_ride", {.phone_connected = true, .phone_msg_ms = NOW, .speed_kmh = 48, .speed_src = SPD_PHONE, .has_g = true,
                  .g_lat = -0.27f, .g_lon = 0.11f, .has_lean = true, .lean_deg = 22, .sys_batt = true, .sys_batt_pct = 76,
                  .pos_ok = true, .pos_hdg = 35}, .dial = "hud"},
    {"bms_pal1", {.phone_connected = true, .phone_msg_ms = NOW, .speed_kmh = 42, .speed_src = SPD_PHONE}, .dial = "bms", .taps = 1},
#define MAPS(h) {NAVX('R', 180, 90, 42), .pos_ok = true, .pos_hdg = h}
    {"map_pal0", MAPS(0), .dial = "map"},
    {"map_pal1", MAPS(0), .dial = "map", .taps = 1},
    {"map_pal2", MAPS(0), .dial = "map", .taps = 1},
    {"map_pal3", MAPS(0), .dial = "map", .taps = 1},
    {"map_pal4", MAPS(0), .dial = "map", .taps = 1},
    {"map_pal5", MAPS(0), .dial = "map", .taps = 1},
    {"map_pal6", MAPS(0), .dial = "map", .taps = 1},
    {"map_pal7", MAPS(0), .dial = "map", .taps = 1},
    {"map_pal8", MAPS(0), .dial = "map", .taps = 1},
    {"map_pal9", MAPS(20), .dial = "map", .taps = 1},
    {"map_pal10", MAPS(0), .dial = "map", .taps = 1},
};

// 弹出层场景：盖在 pixel 表盘的导航页上
static const scene_t popups[] = {
    {"call_name", {NAVX('R', 300, 0, 40), .call_on = true, .call_ms = NOW - 700, .call_seen_ms = NOW,
                   .call_num = "13800138000"}, .img = {[2] = "张三"}},
    {"call_number", {NAVX('R', 300, 0, 40), .call_on = true, .call_ms = NOW - 300, .call_seen_ms = NOW,
                     .call_num = "+8613800138000"}},
    {"call_unknown_hold", {NAVX('R', 300, 0, 40), .call_on = true, .call_ms = NOW - 300, .call_seen_ms = NOW},
     .taps = 1},
    {"pair_code", {.phone_connected = true, .pair_state = 1, .pair_code = 48213, .ble_name = "S3-Gate-1A2B"}},
    {"pair_locked", {.phone_connected = true, .pair_state = 2, .ble_name = "S3-Gate-1A2B"}},
    // 通知（#SN）：卡片盖在导航页上，表盘压暗。标题、正文是手机渲染的图片栏 12、13
    {"note_wechat", {NAVX('R', 300, 0, 40), .note_on = true, .note_id = 3, .note_app = 1, .note_ms = NOW - 1000},
     .img = {[12] = "张三", [13] = "晚上一起吃饭吗？\n七点老地方，别迟到"}},
    {"note_noimg", {NAVX('R', 300, 0, 40), .note_on = true, .note_id = 4, .note_app = 3, .note_ms = NOW - 1000}},
};

static const scene_t bike[] = {
    {"nosensor", {0}},
    // 只有手机：GPS 车速，坡度只有 GPS 海拔算的粗略值（质量 1，bike_grid 灰字不铺色），累计爬升手机算
    {"phone_only", {.speed_kmh = 21.6f, .speed_src = SPD_PHONE, .phone_connected = true, .phone_msg_ms = NOW,
                    .grade_x10 = 24, .grade_q = 1, .grade_ms = NOW, .gps_ms = NOW, .alt_ok = true, .alt_m = 43.2f,
                    .gps_sats = 9, .hdop = 1.2f, .gps_acc_m = 6, .asc_m = 87}},
    // 坡度 4.6 %（黄）、累计爬升 312 m、左腿 49 %（B3：手机 #CG #SG、功率计平衡）
    {"riding", {.csc_connected = true, .speed_kmh = 28.4f, .speed_src = SPD_CSC, .cadence_rpm = 86,
                .trip_km = 12.34f, .ride_s = 3723, .max_kmh = 42.3f,
                .has_hr = true, .hr_bpm = 162, .hr_zone = 4, .has_power = true, .power_w = 231, .power_zone = 3,
                .power_bal = 49, .phone_connected = true, .phone_msg_ms = NOW, .grade_x10 = 46, .grade_q = 2,
                .grade_ms = NOW, .gps_ms = NOW, .alt_ok = true, .alt_m = 286.4f, .gps_sats = 12, .hdop = 0.9f,
                .gps_acc_m = 4, .asc_m = 312, .zone_s = {420, 1260, 980, 760, 240, 45, 8}}},
    // 下坡 -3 %（灰）、累计爬升四位数
    {"fast", {.csc_connected = true, .speed_kmh = 58.2f, .speed_src = SPD_CSC, .cadence_rpm = 118,
              .trip_km = 123.4f, .ride_s = 37230, .max_kmh = 61.8f,
              .has_hr = true, .hr_bpm = 181, .hr_zone = 5, .has_power = true, .power_w = 612, .power_zone = 7,
              .power_bal = 51, .phone_connected = true, .phone_msg_ms = NOW, .grade_x10 = -30, .grade_q = 2,
              .grade_ms = NOW, .gps_ms = NOW, .alt_ok = true, .alt_m = 1204.0f, .gps_sats = 11, .hdop = 1.0f,
              .gps_acc_m = 5, .asc_m = 1856}},
    {"nav_R300", {.csc_connected = true, .speed_kmh = 32.5f, .speed_src = SPD_CSC, .cadence_rpm = 88,
                  .trip_km = 48.27f, .ride_s = 6128, .max_kmh = 51.2f,
                  .has_hr = true, .hr_bpm = 138, .hr_zone = 2, .has_power = true, .power_w = 168, .power_zone = 2, .phone_connected = true, .phone_msg_ms = NOW,
                  .nav_active = true, .nav_dir = 'R', .nav_dist_m = 300, .zone_s = {900, 2600, 1800, 700, 120, 8, 0}},
     .img = {"科苑路"}},
    {"nav_far", {.csc_connected = true, .speed_kmh = 24.1f, .speed_src = SPD_CSC, .cadence_rpm = 72,
                 .trip_km = 8.5f, .ride_s = 1500, .max_kmh = 38.0f, .phone_connected = true, .phone_msg_ms = NOW,
                 .nav_active = true, .nav_dir = 'L', .nav_dist_m = 1850, .nav_has_angle = true, .nav_angle = -120}},
    // 环岛右转出口（#SC,1,90）
    {"nav_ring", {.csc_connected = true, .speed_kmh = 21.3f, .speed_src = SPD_CSC, .cadence_rpm = 80,
                  .trip_km = 8.5f, .ride_s = 1500, .max_kmh = 38.0f, .phone_connected = true, .phone_msg_ms = NOW,
                  .nav_active = true, .nav_dir = 'R', .nav_dist_m = 140, .nav_ring = 1, .nav_ring_has_exit = true, .nav_ring_exit = 90}},
#define BIKE_CLIMBING .csc_connected = true, .speed_kmh = 13.2f, .speed_src = SPD_CSC, .cadence_rpm = 74, \
    .trip_km = 31.6f, .ride_s = 5420, .max_kmh = 48.0f, .has_hr = true, .hr_bpm = 168, .hr_zone = 4, \
    .phone_connected = true, .phone_msg_ms = NOW, .grade_x10 = 100, .grade_q = 2, .grade_ms = NOW
    // 爬坡二期：2350 m 均坡 6.4%，已骑 1300 m，中间一段 -2% 下坡（灰），顶部 13%（紫）；实时坡度 10%
    {"climb", {BIKE_CLIMBING, .climb_state = 2, .climb_pid = 7, .climb_idx = 2, .climb_cnt = 3, .climb_len_m = 2350,
               .climb_avg_x10 = 64, .climb_done_m = 1300, .climb_left_m = 1050, .climb_asc_left_m = 94,
               .climb_left_avg_x10 = 89, .climb_ms = NOW, .profile_id = 7, .profile_n = 48, .profile_step_m = 50,
               .profile_dm = {8500, 8510, 8520, 8530, 8540, 8560, 8580, 8600, 8620, 8640, 8660, 8695, 8730, 8765, 8800,
                              8835, 8870, 8905, 8940, 8930, 8920, 8910, 8935, 8960, 8985, 9010, 9035, 9060, 9110, 9160,
                              9210, 9260, 9310, 9360, 9410, 9460, 9525, 9590, 9655, 9720, 9785, 9815, 9845, 9875, 9905,
                              9935, 9965, 9995}}, .dial = "climb"},
    // 爬坡一期：只知道已爬的 650 m，共几段和剩余三项 --，剖面画已爬部分；实时坡度 4.6%
    {"climb_p1", {BIKE_CLIMBING, .grade_x10 = 46, .climb_state = 2, .climb_pid = 3, .climb_idx = 1, .climb_cnt = -1,
                  .climb_len_m = 650, .climb_avg_x10 = 52, .climb_done_m = 650, .climb_left_m = -1,
                  .climb_asc_left_m = -1, .climb_left_avg_x10 = -1, .climb_ms = NOW, .profile_id = 3, .profile_n = 14,
                  .profile_step_m = 50, .profile_dm = {3200, 3215, 3235, 3260, 3285, 3315, 3345, 3370, 3405, 3435, 3460,
                                                       3490, 3510, 3535}}, .dial = "climb"},
    // 手机断了 6 秒：爬坡读数和剖面都是 --，坡度也过期
    {"climb_stale", {BIKE_CLIMBING, .climb_state = 2, .climb_pid = 3, .climb_idx = 1, .climb_ms = NOW - 6000,
                     .grade_ms = NOW - 6000, .profile_id = 3, .profile_n = 2, .profile_step_m = 50,
                     .profile_dm = {3200, 3215}}, .dial = "climb"},
    // 过坡顶（#CS 状态 3）：标题「登顶」，同 climb 的剖面
    {"climb_summit", {BIKE_CLIMBING, .climb_state = 3, .climb_pid = 7, .climb_idx = 2, .climb_cnt = 3, .climb_len_m = 2350,
                      .climb_avg_x10 = 64, .climb_done_m = 2350, .climb_left_m = 0, .climb_asc_left_m = 0,
                      .climb_left_avg_x10 = -1, .climb_ms = NOW, .profile_id = 7, .profile_n = 48, .profile_step_m = 50,
                      .profile_dm = {8500, 8510, 8520, 8530, 8540, 8560, 8580, 8600, 8620, 8640, 8660, 8695, 8730, 8765,
                                     8800, 8835, 8870, 8905, 8940, 8930, 8920, 8910, 8935, 8960, 8985, 9010, 9035, 9060,
                                     9110, 9160, 9210, 9260, 9310, 9360, 9410, 9460, 9525, 9590, 9655, 9720, 9785, 9815,
                                     9845, 9875, 9905, 9935, 9965, 9995}}, .dial = "climb"},
    // 骑行模型建议换轻到 50x19、换后踏频 88：bike_grid、cards、turn、graph（graph 的在最后，免得动它的历史曲线）顶部出提示条
#define BIKE_SHIFT .csc_connected = true, .speed_kmh = 24.8f, .speed_src = SPD_CSC, .cadence_rpm = 70, .trip_km = 12.34f, \
    .ride_s = 3723, .max_kmh = 42.3f, .has_hr = true, .hr_bpm = 150, .hr_zone = 3, .model_on = true, .shift_dir = 2, \
    .gear_f = 50, .gear_r = 17, .shift_f = 50, .shift_r = 19, .tgt_cad = 88
    {"shift_easier", {BIKE_SHIFT}, .dial = "grid"},
    {"shift_easier", {BIKE_SHIFT}, .dial = "cards"},
    {"shift_easier", {BIKE_SHIFT}, .dial = "turn"},
    // 没下发齿比：只给方向和当前踏频（踏频 102 高于习惯 → 换重）
    {"shift_nogear", {.csc_connected = true, .speed_kmh = 33.5f, .speed_src = SPD_CSC, .cadence_rpm = 102,
                      .model_on = true, .shift_dir = 1}, .dial = "grid"},
    // 没有功率计：骑行模型的估算功率 186 W（区间 2），格名换成「估算功率」
    {"power_est", {.csc_connected = true, .speed_kmh = 27.1f, .speed_src = SPD_CSC, .cadence_rpm = 84, .has_hr = true,
                   .hr_bpm = 142, .hr_zone = 2, .model_on = true, .pwr_est = true, .power_est_w = 186.4f, .zone = 2},
     .dial = "grid"},
    // 爬坡页上也叠提示条
    {"climb_shift", {BIKE_CLIMBING, .climb_state = 2, .climb_pid = 3, .climb_idx = 1, .climb_cnt = -1,
                     .climb_len_m = 650, .climb_avg_x10 = 52, .climb_done_m = 650, .climb_left_m = -1,
                     .climb_asc_left_m = -1, .climb_left_avg_x10 = -1, .climb_ms = NOW, .profile_id = 3, .profile_n = 14,
                     .profile_step_m = 50, .profile_dm = {3200, 3215, 3235, 3260, 3285, 3315, 3345, 3370, 3405, 3435,
                                                          3460, 3490, 3510, 3535},
                     .model_on = true, .shift_dir = 2, .gear_f = 34, .gear_r = 21, .shift_f = 34, .shift_r = 23,
                     .tgt_cad = 81}, .dial = "climb"},
#define BIKE_RIDING .csc_connected = true, .speed_kmh = 28.4f, .speed_src = SPD_CSC, .cadence_rpm = 86, \
    .trip_km = 12.34f, .ride_s = 3723, .max_kmh = 42.3f, \
    .has_hr = true, .hr_bpm = 162, .hr_zone = 4, .has_power = true, .power_w = 231, .power_zone = 3
    // 骑行模型结果（bike_coach、bike_graph 的目标带）：CP 250、W' 20000、FTP 250，平路目标 188 ± 5% → 179–197 W
#define BIKE_MODEL(pw, lo, hi, wb, z) BIKE_RIDING, .power_w = pw, .power_zone = z, .model_on = true, .wbal_j = wb, \
    .wp_j = 20000, .ftp_w = 250, .zone = z, .tgt_lo_w = lo, .tgt_hi_w = hi, .gear_f = 50, .gear_r = 17, .power_est_w = NAN
    // 带内（绿）：231 W 在 220–243 W 里（5% 坡目标升高），W'bal 78%
    {"coach_in", {BIKE_MODEL(231, 220.4f, 243.6f, 15600, 3)}, .dial = "coach"},
    // 低于带（蓝），W'bal 41%（黄）
    {"coach_below", {BIKE_MODEL(152, 178.6f, 197.4f, 8200, 2)}, .dial = "coach"},
    // 高于带（红），W'bal 12%（红），同时建议换轻到 50x19、换后踏频 79
    {"coach_above", {BIKE_MODEL(342, 178.6f, 197.4f, 2400, 6), .cadence_rpm = 70, .shift_dir = 2, .shift_f = 50,
                     .shift_r = 19, .tgt_cad = 79}, .dial = "coach"},
    // 没有功率计：估算 186 W（标「估」）、区间 Z2 估，W'bal --；没下发齿比，档位 --
    {"coach_est", {.csc_connected = true, .speed_kmh = 27.1f, .speed_src = SPD_CSC, .cadence_rpm = 84, .model_on = true,
                   .pwr_est = true, .power_est_w = 186.4f, .zone = 2, .wbal_j = NAN, .ftp_w = 250, .tgt_lo_w = 178.6f,
                   .tgt_hi_w = 197.4f}, .dial = "coach"},
    // bike_graph 区间条上的目标带：带内绿、低于蓝、高于红；估算功率标「估」
    {"band_in", {BIKE_MODEL(231, 220.4f, 243.6f, 15600, 3)}, .dial = "graph"},
    {"band_below", {BIKE_MODEL(152, 178.6f, 197.4f, 8200, 2)}, .dial = "graph"},
    {"band_above", {BIKE_MODEL(342, 178.6f, 197.4f, 2400, 6)}, .dial = "graph"},
    {"band_est", {.csc_connected = true, .speed_kmh = 27.1f, .speed_src = SPD_CSC, .cadence_rpm = 84, .model_on = true,
                  .pwr_est = true, .power_est_w = 186.4f, .zone = 2, .wbal_j = NAN, .ftp_w = 250, .tgt_lo_w = 178.6f,
                  .tgt_hi_w = 197.4f}, .dial = "graph"},
    // segment 用：riding 同状态，车速 15.8，10:30
    // 赛段（B04）坡度色块：15% 和 -6%（下坡灰）
    {"seg_g15", {BIKE_RIDING, .grade_x10 = 150, .grade_q = 2, .grade_ms = NOW}, .dial = "segment"},
    {"seg_gm6", {BIKE_RIDING, .grade_x10 = -60, .grade_q = 2, .grade_ms = NOW}, .dial = "segment"},
    // 赛段（B04）：导航剩余 3.25 km、10:52 到（剩 22 分钟），爬坡剖面同 climb 场景，实时坡度 8.7%
    {"seg_ref", {BIKE_RIDING, .speed_kmh = 15.8f, .phone_connected = true, .phone_msg_ms = NOW, .nav_active = true,
                 .nav_dir = 'S', .nav_dist_m = 800, .trip_on = true, .trip_remain_m = 3250, .trip_eta = 1052,
                 .grade_x10 = 87, .grade_q = 2, .grade_ms = NOW, .climb_state = 2, .climb_pid = 7, .climb_idx = 2,
                 .climb_cnt = 3, .climb_len_m = 2350, .climb_done_m = 1300, .climb_left_m = 1050, .climb_ms = NOW,
                 .profile_id = 7, .profile_n = 48, .profile_step_m = 50,
                 .profile_dm = {8500, 8510, 8520, 8530, 8540, 8560, 8580, 8600, 8620, 8640, 8660, 8695, 8730, 8765, 8800,
                                8835, 8870, 8905, 8940, 8930, 8920, 8910, 8935, 8960, 8985, 9010, 9035, 9060, 9110, 9160,
                                9210, 9260, 9310, 9360, 9410, 9460, 9525, 9590, 9655, 9720, 9785, 9815, 9845, 9875, 9905,
                                9935, 9965, 9995}}, .dial = "segment", .clock = {true, 10, 30, 0}},
    // riding 同状态，先喂 5 分钟起伏车速
    {"riding_5min", {BIKE_RIDING}, .dial = "graph", .hist_min = 5},
    // riding 加坡度 3.2% 和 5 分钟车速历史，点一下换配色。配色存在静态变量里，这个场景必须是 graph 的最后一个
    {"graph_pal1", {BIKE_RIDING, .grade_x10 = 32, .grade_q = 2, .grade_ms = NOW}, .dial = "graph", .taps = 1, .hist_min = 5},
    {"shift_easier", {BIKE_SHIFT}, .dial = "graph"},
#define BIKE_NAV_R300 .csc_connected = true, .speed_kmh = 32.5f, .speed_src = SPD_CSC, .cadence_rpm = 88, .trip_km = 48.27f, \
    .ride_s = 6128, .max_kmh = 51.2f, .has_hr = true, .hr_bpm = 138, .hr_zone = 2, .has_power = true, .power_w = 168, \
    .power_zone = 2, .phone_connected = true, .phone_msg_ms = NOW, .nav_active = true, .nav_dir = 'R', .nav_dist_m = 300, \
    .zone_s = {900, 2600, 1800, 700, 120, 8, 0}
    // nav_R300 同状态，点一下换配色（各自表盘的最后一个）
    {"turn_pal1", {BIKE_NAV_R300}, .dial = "turn", .taps = 1, .img = {"科苑路"}},
    {"grid_pal1", {BIKE_NAV_R300}, .dial = "grid", .taps = 1, .img = {"科苑路"}},
};

#define CAR_CRUISE .obd_connected = true, OBD_HAS, .speed_kmh = 88, .speed_src = SPD_OBD, .rpm = 2600, .coolant_c = 90, \
    .batt_v = 14.1f, .has_fuel = true, .has_throttle = true, .throttle_pct = 23
static const scene_t car[] = {
    {"noobd", {0}},
    // OBD 实时，但车只回转速：水温、电压、油量、油门都没有，对应位置「--」，弧和指针不走
    {"obd_part", {.obd_connected = true, .has_rpm = true, .speed_kmh = 88, .speed_src = SPD_OBD, .rpm = 2600}},
    {"idle", {.obd_connected = true, OBD_HAS, .speed_src = SPD_OBD, .rpm = 770, .coolant_c = 72, .batt_v = 13.4f, .has_fuel = true, .fuel_pct = 62}},
    {"cruise", {.obd_connected = true, OBD_HAS, .speed_kmh = 88, .speed_src = SPD_OBD, .rpm = 2600, .coolant_c = 90, .batt_v = 14.1f, .has_fuel = true, .fuel_pct = 89,
                .has_throttle = true, .throttle_pct = 23, .smooth_pct = 73, .smooth_min = 20, .has_g = true, .g_lat = 0.3f, .g_lon = -0.2f}},   // G：右转 0.3 g、刹车 0.2 g
    {"redline", {.obd_connected = true, OBD_HAS, .speed_kmh = 132, .speed_src = SPD_OBD, .rpm = 6500, .coolant_c = 108, .batt_v = 11.4f, .has_fuel = true, .fuel_pct = 15,
                 .smooth_pct = 28, .smooth_min = 35}},
    {"nav_L320", {.obd_connected = true, OBD_HAS, .speed_kmh = 64, .speed_src = SPD_OBD, .rpm = 2100, .coolant_c = 91, .batt_v = 14.0f,
                  .phone_connected = true, .phone_msg_ms = NOW, .nav_active = true, .nav_dir = 'L', .nav_dist_m = 320,
                  .nav_has_angle = true, .nav_angle = -100, .smooth_pct = 55, .smooth_min = 12}},
    // 环岛右转出口（#SC,1,90）
    {"nav_ring", {CAR_CRUISE, .fuel_pct = 89, .phone_connected = true, .phone_msg_ms = NOW, .nav_active = true, .nav_dir = 'R',
                  .nav_dist_m = 180, .light_dist_m = -1, .nav_ring = 1, .nav_ring_has_exit = true, .nav_ring_exit = 90}},
    // junction 用：左转 559 m，带行程
    {"nav_L559", {CAR_CRUISE, .fuel_pct = 89, .phone_connected = true, .phone_msg_ms = NOW, .nav_active = true, .nav_dir = 'L',
                  .nav_dist_m = 559, .light_dist_m = -1, TRIP(3200, 1542, 2, 9000)}, .dial = "junction", .img = {"中山北路"}},
    // cockpit 用：照参考图的状态（右转 1.2 km、88 km/h、油量 78%、续航 426 km、D 档）
    {"cockpit_ref", {CAR_CRUISE, .fuel_pct = 78, .has_range = true, .range_km = 426, .gear = 'D', .phone_connected = true,
                     .phone_msg_ms = NOW, .nav_active = true, .nav_dir = 'R', .nav_dist_m = 1200, .light_dist_m = -1,
                     TRIP(12300, 1925, 4, 20000), .pos_ok = true, .pos_frame = 1}, .dial = "cockpit", .demo_route = true},
    // 专用场景：只给指定表盘渲染（cruise 同状态，改油量或时间）
    {"cruise_fuel34", {CAR_CRUISE, .fuel_pct = 34}, .dial = "fuelring"},
    {"dualscale_odo", {CAR_CRUISE, .fuel_pct = 89, .has_odo = true, .odo_km = 12345.6f}, .dial = "dualscale"},   // 总里程 PID 0xA6
    // 橙针：发动机负荷 PID 0x04 近似功率（0–100% → 0–50 刻度）；cruise 场景没有负荷 = 不画橙针
    {"dualscale_load30", {CAR_CRUISE, .fuel_pct = 89, .has_load = true, .load_pct = 30}, .dial = "dualscale"},
    {"dualscale_load80", {CAR_CRUISE, .fuel_pct = 89, .has_load = true, .load_pct = 80}, .dial = "dualscale"},
    {"clock_1748", {CAR_CRUISE, .fuel_pct = 79}, .dial = "digiclock", .clock = {true, 17, 48, 0}},
    {"clock_030245", {CAR_CRUISE, .fuel_pct = 89}, .dial = "analog", .clock = {true, 3, 2, 45}},
    {"led_idle", {.obd_connected = true, OBD_HAS, .speed_kmh = 0, .speed_src = SPD_OBD, .rpm = 0, .coolant_c = 72, .batt_v = 12.6f,
                  .has_fuel = true, .fuel_pct = 62}, .dial = "led"},   // 熄火：0 km/h、0 rpm
    {"fill_48", {CAR_CRUISE, .speed_kmh = 48, .fuel_pct = 74}, .dial = "fill"},
    // 点一下切到配色 1。fill 的调色板存在静态变量里，这个场景必须是 fill 的最后一个
    {"fill_pal1", {CAR_CRUISE, .speed_kmh = 60, .fuel_pct = 84}, .dial = "fill", .taps = 1},
    {"radialclock_ref", {CAR_CRUISE, .fuel_pct = 89}, .dial = "radialclock", .clock = {true, 17, 6, 41, .mday = 15}},
    {"limit_20", {CAR_CRUISE, .speed_kmh = 20, .fuel_pct = 89}, .dial = "limit"},
    {"racetrack_ref", {CAR_CRUISE, .speed_kmh = 46, .fuel_pct = 75}, .dial = "racetrack", .clock = {true, 15, 44, 0}},
    {"wave_ref", {CAR_CRUISE, .fuel_pct = 84}, .dial = "wave", .clock = {true, 9, 19, 0}},
    {"compass_180", {CAR_CRUISE, .phone_connected = true, .phone_msg_ms = NOW, .pos_ok = true, .pos_hdg = 180}, .dial = "compass"},
    {"sticker_26", {CAR_CRUISE, .speed_kmh = 26, .fuel_pct = 90}, .dial = "sticker"},
    {"graffiti_97", {CAR_CRUISE, .speed_kmh = 97}, .dial = "graffiti"},
    {"infinity_g", {CAR_CRUISE, .fuel_pct = 50}, .dial = "infinity", .clock = {true, 14, 52, 35, .wday = 1}},
    // 点一下换配色，存在静态变量里，这个场景必须是 infinity 的最后一个
    {"infinity_o", {CAR_CRUISE, .fuel_pct = 18}, .dial = "infinity", .taps = 1, .clock = {true, 21, 57, 11}},
    {"sunmoon_gear", {CAR_CRUISE, .speed_kmh = 46, .gear = '3', .night_cfg = 1}, .dial = "sunmoon"},   // 档位框写档位
    {"sunmoon_day", {.obd_connected = true, OBD_HAS, .speed_kmh = 0, .speed_src = SPD_OBD, .rpm = 650, .coolant_c = 91, .batt_v = 13.1f,
                     .has_fuel = true, .fuel_pct = 62, .night_cfg = 1}, .dial = "sunmoon"},
    // 点一下切到夜版皮肤，存在静态变量里，这个场景必须是 sunmoon 的最后一个
    {"sunmoon_night", {.obd_connected = true, OBD_HAS, .speed_kmh = 0, .speed_src = SPD_OBD, .rpm = 770, .coolant_c = 72, .batt_v = 11.4f,
                       .has_fuel = true, .fuel_pct = 62, .night_cfg = 2}, .dial = "sunmoon", .taps = 1},
    // 点一下切到样式 1，存在静态变量里，这个场景必须是 gtarget 的最后一个
    {"gtarget_pal1", {CAR_CRUISE, .fuel_pct = 89}, .dial = "gtarget", .taps = 1},
    {"black_pal1", {.obd_connected = true, OBD_HAS, .speed_src = SPD_OBD, .rpm = 770, .coolant_c = 72, .batt_v = 11.4f, .has_fuel = true, .fuel_pct = 62}, .dial = "black", .taps = 1},
    {"triring_pal1", {.obd_connected = true, OBD_HAS, .speed_src = SPD_OBD, .rpm = 750, .coolant_c = 92, .batt_v = 13.2f, .has_fuel = true, .fuel_pct = 62,
                      .smooth_pct = 100, .smooth_min = 4}, .dial = "triring", .taps = 1},
    {"rotor_pal1", {.obd_connected = true, OBD_HAS, .speed_src = SPD_OBD, .rpm = 770, .coolant_c = 91, .batt_v = 13.1f, .has_fuel = true, .fuel_pct = 62}, .dial = "rotor", .taps = 1},
    {"lcd_pal1", {CAR_CRUISE, .speed_kmh = 20, .rpm = 1093, .coolant_c = 73, .fuel_pct = 62}, .dial = "lcd", .taps = 1},
    {"sweep_pal1", {CAR_CRUISE, .speed_kmh = 0, .rpm = 770, .fuel_pct = 93}, .dial = "sweep", .taps = 1},
    {"sweep_pal2", {CAR_CRUISE, .speed_kmh = 77, .fuel_pct = 70}, .dial = "sweep", .taps = 1},
    {"needle_pal1", {CAR_CRUISE, .speed_kmh = 0, .rpm = 770, .fuel_pct = 75}, .dial = "needle", .taps = 1},
    {"needle_pal1_53", {CAR_CRUISE, .speed_kmh = 53, .fuel_pct = 100}, .dial = "needle"},
#define SKIN_IDLE .obd_connected = true, OBD_HAS, .speed_kmh = 0, .speed_src = SPD_OBD, .rpm = 770, .coolant_c = 72, .batt_v = 11.4f, \
    .has_fuel = true, .fuel_pct = 62
    // skin：皮肤号存在静态变量里，点按累计。skin_neon 不点（皮肤 0），skin_violet 点一下到 1，skin_bear 再点一下到 2，必须按这个顺序排在 skin 最后
    {"skin_neon", {SKIN_IDLE}, .dial = "skin"},
    {"skin_thr3", {SKIN_IDLE, .has_throttle = true, .throttle_pct = 3}, .dial = "skin"},     // 油门一行居中、数值变宽不跳
    {"skin_thr100", {SKIN_IDLE, .has_throttle = true, .throttle_pct = 100}, .dial = "skin"},
    {"skin_violet", {SKIN_IDLE}, .dial = "skin", .taps = 1},
    {"skin_bear", {SKIN_IDLE, .rpm = 199}, .dial = "skin", .taps = 1},
    // camo：配色存在静态变量里，camo_pal1 点一下到配色 1，必须是 camo 的最后一个
    {"camo_ref", {CAR_CRUISE, .speed_kmh = 0, .fuel_pct = 68}, .dial = "camo", .clock = {true, 21, 18, 0}},
    {"camo_pal1", {CAR_CRUISE, .speed_kmh = 96, .fuel_pct = 38}, .dial = "camo", .taps = 1, .clock = {true, 22, 20, 0}},
    // gcross：配色存在静态变量里，点按跨场景累计（0 黄 → 1 白 → 2 红夜间），这两个必须按顺序排在 gcross 最后
    {"gcross_pal1", {CAR_CRUISE}, .dial = "gcross", .taps = 1},
    {"gcross_pal2", {CAR_CRUISE}, .dial = "gcross", .taps = 1},   // 累计：pal1 已点到 1，再点一下到 2
    // road：点一下换配色，存在静态变量里，必须是 road 的最后一个
    {"road_pal1", {CAR_CRUISE}, .dial = "road", .taps = 1},
    {"spectrum_1024", {CAR_CRUISE}, .dial = "spectrum", .clock = {true, 10, 24, 0}},
    {"waveclock_2107", {CAR_CRUISE}, .dial = "waveclock", .clock = {true, 21, 7, 0}},
    // 音乐频谱（#SV / 仪表麦克风，main/music_spec.h）：响、轻、断了以后的平线（最后一条超过 0.5 秒）
#define SPEC_HI .spec_src = 1, .spec_n = 16, .spec = {150, 215, 250, 235, 200, 170, 190, 215, 175, 140, 160, 130, 105, 120, 85, 60}
#define SPEC_LO .spec_src = 1, .spec_n = 16, .spec = {70, 95, 80, 60, 45, 55, 40, 35, 45, 30, 25, 32, 20, 15, 12, 8}
    {"spec_hi", {CAR_CRUISE, SPEC_HI, .spec_ms = NOW}, .dial = "waveclock", .clock = {true, 21, 7, 0}},
    {"spec_lo", {CAR_CRUISE, SPEC_LO, .spec_ms = NOW}, .dial = "waveclock", .clock = {true, 21, 7, 0}},
    {"spec_off", {CAR_CRUISE, SPEC_HI, .spec_ms = NOW - 2000}, .dial = "waveclock", .clock = {true, 21, 7, 0}},
    {"spec_hi", {CAR_CRUISE, .fuel_pct = 84, SPEC_HI, .spec_ms = NOW}, .dial = "wave", .clock = {true, 9, 19, 0}},
    {"spec_lo", {CAR_CRUISE, .fuel_pct = 84, SPEC_LO, .spec_ms = NOW}, .dial = "wave", .clock = {true, 9, 19, 0}},
    {"spec_off", {CAR_CRUISE, .fuel_pct = 84, SPEC_HI, .spec_ms = NOW - 2000}, .dial = "wave", .clock = {true, 9, 19, 0}},
    // split：点按累计，pal1 后再点一下到 pal2
    {"split_pal1", {CAR_CRUISE, .fuel_pct = 89, .phone_connected = true, .phone_msg_ms = NOW, .nav_active = true, .nav_dir = 'S',
                    .nav_dist_m = 1900, .light_dist_m = -1}, .dial = "split", .taps = 1},
    {"split_pal2", {CAR_CRUISE, .fuel_pct = 89, .phone_connected = true, .phone_msg_ms = NOW, .nav_active = true, .nav_dir = 'L',
                    .nav_dist_m = 94, .nav_has_angle = true, .nav_angle = -90, .light_dist_m = -1}, .dial = "split", .taps = 1},
    // G 值：右转 0.3 g、刹车 0.2 g。点按累计：gtarget 前面停在样式 1、gcross 停在配色 2，再点几下把其余样式也出图
    {"g_demo", {CAR_CRUISE, .has_g = true, .g_lat = 0.3f, .g_lon = -0.2f}},
    {"g_demo_t1", {CAR_CRUISE, .has_g = true, .g_lat = 0.3f, .g_lon = -0.2f}, .dial = "gtarget", .taps = 1},
    {"g_demo_t1", {CAR_CRUISE, .has_g = true, .g_lat = 0.3f, .g_lon = -0.2f}, .dial = "gcross", .taps = 1},
    {"g_demo_t2", {CAR_CRUISE, .has_g = true, .g_lat = 0.3f, .g_lon = -0.2f}, .dial = "gcross", .taps = 1},
    // 电车（车不回转速 PID）：读到功率 32 kW / 读不到功率。burst 先点一下到粉白款（中间大字显示功率）
    {"ev_kw", {CAR_CRUISE, .rpm = 0, .rpm_pid = -1, .has_ev_kw = true, .ev_kw = 32}, .dial = "pointer"},
    {"ev_nokw", {CAR_CRUISE, .rpm = 0, .rpm_pid = -1}, .dial = "pointer"},
    {"ev_kw", {CAR_CRUISE, .rpm = 0, .rpm_pid = -1, .has_ev_kw = true, .ev_kw = 32}, .dial = "burst", .taps = 1},
    {"ev_nokw", {CAR_CRUISE, .rpm = 0, .rpm_pid = -1}, .dial = "burst"},
    {"ev_mode", {CAR_CRUISE, .rpm = 0, .rpm_pid = -1, .has_ev_kw = true, .ev_kw = 32, .has_ev_mode = true, .ev_mode = "ECO"}, .dial = "burst"},
    {"ice_gear", {CAR_CRUISE, .gear = '4'}, .dial = "burst"},
    // 设置键 ctmp = 1：车内温度那格改用 OBD 车外温度 8 ℃（板上估算 23 ℃ 不用）
    {"cabin_amb", {CAR_CRUISE, .has_cabin = false, .cabin_ambient = true, .has_ambient = true, .ambient_c = 8}, .dial = "cabin"},
    // 电机功率：回收 25 kW / 输出 32 kW（has_ev_kw，车厂私有 PID）
    {"ev_regen", {CAR_CRUISE, .speed_kmh = 58, .rpm = 0, .rpm_pid = -1, .has_ev_kw = true, .ev_kw = -25, .fuel_pct = 43}, .dial = "powerbar"},
    {"ev_kw", {CAR_CRUISE, .rpm = 0, .rpm_pid = -1, .has_ev_kw = true, .ev_kw = 32}, .dial = "powerbar"},
    {"ev_kw", {CAR_CRUISE, .rpm = 0, .rpm_pid = -1, .has_ev_kw = true, .ev_kw = 32}, .dial = "gforce"},
    // 日/夜 小字：设置键 nig = 1 白天、2 夜间（当前那一半亮）
    // compassclock 红弧：导航中指向下一个路口（示例路线，路口在车正北 200 m）。航向 45 → 路口在左前，315 → 右前，180 → 正后
#define CC_NAV(h) {CAR_CRUISE, .phone_connected = true, .phone_msg_ms = NOW, .nav_active = true, .nav_dir = 'R', \
                   .nav_dist_m = 200, .pos_ok = true, .pos_frame = 1, .pos_hdg = h}
    {"cc_left", CC_NAV(45), .dial = "compassclock", .demo_route = true},
    {"cc_right", CC_NAV(315), .dial = "compassclock", .demo_route = true},
    {"cc_back", CC_NAV(180), .dial = "compassclock", .demo_route = true},
    {"cc_nonav", {CAR_CRUISE}, .dial = "compassclock"},
    {"dn_day", {CAR_CRUISE, .night_cfg = 1}, .dial = "black"},
    {"dn_night", {CAR_CRUISE, .night_cfg = 2}, .dial = "black"},
    {"dn_day", {CAR_CRUISE, .night_cfg = 1}, .dial = "bluerpm"},
    {"dn_night", {CAR_CRUISE, .night_cfg = 2}, .dial = "bluerpm"},
    {"dn_day", {SKIN_IDLE, .night_cfg = 1}, .dial = "skin"},
    {"dn_night", {SKIN_IDLE, .night_cfg = 2}, .dial = "skin"},
    // junction：点按累计，配色 1–3 不导航时各一张（导航中各配色看全彩地图场景 fcmap_*_pN）。放在表尾，免得后面的场景停在别的配色
    {"junction_pal1", {CAR_CRUISE, .fuel_pct = 89, .phone_connected = true, .phone_msg_ms = NOW}, .dial = "junction", .taps = 1},
    {"junction_pal2", {CAR_CRUISE, .fuel_pct = 89, .phone_connected = true, .phone_msg_ms = NOW}, .dial = "junction", .taps = 1},
    {"junction_pal3", {CAR_CRUISE, .fuel_pct = 89, .phone_connected = true, .phone_msg_ms = NOW}, .dial = "junction", .taps = 1},
};

// ---- 演示全满：只给选择页缩略图和 App 导出用（export_scene），评审渲染不跑这些 ----
// 每个模式一个通用场景（dial = NULL）加个别表盘的覆盖（dial = 表盘名）。所有 ride_state 字段都给一个像样的值，
// 让选择页上每个表盘都是有数据的样子；没有数据源、ride_state 里也没有字段的元素（胎压、BMS 电芯等）保持表盘原样。
#define DEMO_COMMON .phone_connected = true, .phone_msg_ms = NOW, .gps_ms = NOW, .alt_ok = true, .alt_m = 286.4f, \
    .gps_sats = 12, .hdop = 0.9f, .gps_acc_m = 4, .asc_m = 312, .pos_ok = true, .pos_frame = 4097, .pos_hdg = 78, \
    .sys_batt = true, .sys_batt_pct = 76, .sys_batt_v = 3.92f, .has_cabin = true, .cabin_c = 23, .has_g = true, \
    .g_lat = 0.3f, .g_lon = -0.2f, .music_have = true, .music_playing = true, .music_actions = 7, .has_cpu = true, \
    .cpu_pct = 37
#define DEMO_IMG .img = {"世纪大道", [5] = "晴天", [6] = "周杰伦"}
#define DEMO_MOTO(m) DEMO_COMMON, NAVX('R', m, 90, 42), TRIP(12300, 1925, 8, 16000), .cam_limit = 60, \
    .cam_limit_dist_m = 320, .lanes = {4, {1, 0, 0, 3}, {0xF, 0, 0, 0xF}}, .light_dist_m = 140, \
    .traf = {2, {{2000, 4500, 2}, {9000, 12000, 3}}}, WX_HOURLY, WX_EXTRA(0), .has_lean = true, \
    .lean_deg = -18, .obd_connected = true, OBD_HAS, .rpm = 5200, .coolant_c = 88, .batt_v = 13.8f, .has_fuel = true, \
    .fuel_pct = 64, .gear = '3', .range_km = 182, .max_kmh = 96, .trip_km = 48.3f, .ride_s = 5420, \
    .stat_ms = NOW, .stat_m = 48300, .stat_min = 90, .stat_max_kmh = 96
static const scene_t demo_moto[] = {
    {"demo", {DEMO_MOTO(180)}, DEMO_IMG},
    // 线框地图 200 m 内会画出右转支路，正好穿过右上角的「CPU 37%」，演示用远一点的转弯
    {"demo", {DEMO_MOTO(620)}, .dial = "wire", DEMO_IMG},
    // 历史曲线要先喂 5 分钟车速（export_dials 照 hist_min 喂）
    {"demo", {DEMO_COMMON, NAVX('R', 180, 90, 42), .has_lean = true, .lean_deg = -18}, .dial = "history", .hist_min = 5},
};
#define DEMO_BIKE DEMO_COMMON, BIKE_MODEL(231, 220.4f, 243.6f, 15600, 3), .power_bal = 49, .grade_x10 = 46, \
    .grade_q = 2, .grade_ms = NOW, .zone_s = {420, 1260, 980, 760, 240, 45, 8}, .wheel_m = 12340
static const scene_t demo_bike[] = {
    {"demo", {DEMO_BIKE}, DEMO_IMG},
    {"demo", {DEMO_BIKE, .nav_active = true, .nav_dir = 'R', .nav_dist_m = 300}, .dial = "turn",
     .img = {"滨江大道"}},
    // 配色 1 是导航版（没导航时显示「等待导航」），两套配色都用导航中的状态
    {"demo", {DEMO_BIKE, .nav_active = true, .nav_dir = 'R', .nav_dist_m = 300}, .dial = "grid",
     .img = {"滨江大道"}},
    {"demo", {DEMO_BIKE, BIKE_CLIMBING, .has_power = true, .power_w = 286, .power_zone = 4, .power_bal = 49,
              .climb_state = 2, .climb_pid = 7, .climb_idx = 2, .climb_cnt = 3, .climb_len_m = 2350,
              .climb_avg_x10 = 64, .climb_done_m = 1300, .climb_left_m = 1050, .climb_asc_left_m = 94,
              .climb_left_avg_x10 = 89, .climb_ms = NOW, .profile_id = 7, .profile_n = 48, .profile_step_m = 50,
              .profile_dm = {8500, 8510, 8520, 8530, 8540, 8560, 8580, 8600, 8620, 8640, 8660, 8695, 8730, 8765, 8800,
                             8835, 8870, 8905, 8940, 8930, 8920, 8910, 8935, 8960, 8985, 9010, 9035, 9060, 9110, 9160,
                             9210, 9260, 9310, 9360, 9410, 9460, 9525, 9590, 9655, 9720, 9785, 9815, 9845, 9875, 9905,
                             9935, 9965, 9995}}, .dial = "climb"},
    {"demo", {DEMO_BIKE}, .dial = "graph", .hist_min = 5},
};
#define DEMO_CAR DEMO_COMMON, CAR_CRUISE, .fuel_pct = 72, .gear = '4', .range_km = 368, .cam_limit = 120, \
    .cam_limit_dist_m = 450, .smooth_pct = 73, .smooth_min = 20
static const scene_t demo_car[] = {
    {"demo", {DEMO_CAR}, DEMO_IMG},
    {"demo", {DEMO_CAR, .nav_active = true, .nav_dir = 'L', .nav_dist_m = 559, .light_dist_m = -1,
              TRIP(3200, 1542, 2, 9000)}, .dial = "junction", .img = {"中山北路"}},
    {"demo", {DEMO_CAR, .nav_active = true, .nav_dir = 'S', .nav_dist_m = 1900, .light_dist_m = -1}, .dial = "split",
     .img = {"中山北路"}},
};
static const struct { const scene_t *v; int n; } demos[] = {
    {demo_moto, sizeof demo_moto / sizeof demo_moto[0]},
    {demo_bike, sizeof demo_bike / sizeof demo_bike[0]},
    {demo_car, sizeof demo_car / sizeof demo_car[0]},
};

static const struct { const scene_t *v; int n; } scenes[] = {
    {moto, sizeof moto / sizeof moto[0]},
    {bike, sizeof bike / sizeof bike[0]},
    {car, sizeof car / sizeof car[0]},
};

// 车速历史喂数用的起伏曲线：t 秒、总长 total 秒，以 base 为基准上下起伏，2:00–2:30 停车（前后各 20 秒减速、起步）
static float hist_speed(float base, float t, float total)
{
    (void)total;
    float v = base * (0.8f + 0.2f * sinf(t * 2 * 3.14159f / 90) + 0.1f * sinf(t * 2 * 3.14159f / 23));
    float d = fabsf(t - 135) - 15;   // 停车段 120–150 秒
    float k = d <= 0 ? 0 : (d >= 20 ? 1 : d / 20);
    return v * k;
}

// 按 5 秒一帧喂 sc->hist_min 分钟。NOW 只有 100 秒，往前倒不出 5 分钟，所以喂数场景整体后移：
// 第一帧在 NOW，最后一帧（调用方按 sc->s 喂、截图）在 NOW + 总长。返回后移量，调用方把 phone_msg_ms 同样后移。
// 每帧的 phone_msg_ms 等于当帧时间（手机一直在发）。其他时间戳字段不后移，喂数场景别用它们。
// 场景用指定初始化器写，没写的字段是 0。续航 0 km 在场景里当「不知道」（同 ride_state_init 的 -1）
static ride_state_t scene_state(const ride_state_t *in)
{
    ride_state_t s = *in;
    if (!s.range_km) s.range_km = -1;
    if (!s.smooth_pct && !s.smooth_min) s.smooth_pct = s.smooth_min = -1;   // 平顺度：两项都没写 = 没有数据
    return s;
}

static int64_t feed_history(const dial_t *dial, const scene_t *sc)
{
    int n = sc->hist_min * 60 / 5;
    for (int i = 0; i < n; i++) {
        uk_now_ms = NOW + (int64_t)i * 5000;
        ride_state_t s = scene_state(&sc->s);
        s.speed_kmh = hist_speed(sc->s.speed_kmh, i * 5.0f, n * 5.0f);
        if (s.phone_msg_ms) s.phone_msg_ms = uk_now_ms;
        hist_sample(&s);
        dial->update(&s);
    }
    uk_now_ms = NOW + (int64_t)n * 5000;
    return (int64_t)n * 5000;
}

static void render(void)
{
    for (int i = 0; i < 3; i++) {   // 让布局、重画都走完
        s_tick += 50;
        lv_timer_handler();
        lv_refr_now(NULL);
    }
}

static lv_indev_data_t s_touch;

static void read_touch(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    *data = s_touch;
}

static void set_touch(lv_indev_t *indev, int x, int y, lv_indev_state_t state)
{
    s_touch.point = (lv_point_t){x, y};
    s_touch.state = state;
    s_tick += 50;
    lv_indev_read(indev);
}

static void tap(lv_indev_t *indev, int x, int y)
{
    lv_obj_update_layout(lv_layer_top());
    set_touch(indev, x, y, LV_INDEV_STATE_PRESSED);
    set_touch(indev, x, y, LV_INDEV_STATE_RELEASED);
}

static int render_system(const char *out, const char *only)
{
    static const char *const names[] = {"sys_panel", "sys_panel_charging", "sys_about"};
    if (only && !strstr(names[0], only) && !strstr(names[1], only) && !strstr(names[2], only)) return 0;

    lv_indev_t *touch = lv_indev_create();
    lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(touch, read_touch);
    int count = 0;
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        if (only && !strstr(names[i], only)) continue;
        preview_ride = (ride_state_t){
            .sys_batt = true, .sys_batt_pct = i == 1 ? 9 : 78, .sys_batt_v = 3.92f,
            .sys_usb = i == 1, .sys_charging = i == 1, .ble_name = "S3-Gate-1A2B",
        };
        panel_open();
        if (i == 2) tap(touch, UK_C + 54, 402);   // 「关于」在右半边
        panel_tick(&preview_ride);
        render();
        char path[512];
        snprintf(path, sizeof path, "%s/%s.png", out, names[i]);
        write_png(path);
        panel_close();
        count++;
    }
    lv_indev_delete(touch);
    return count;
}

// ---- 菜单：主页、表盘选择页（main/menu.c）和长按进度环 ----
// 另出两张「热区图」：每个像素按点下去的结果上色，量手套能不能点准（目标每块 ≥ 95 px ≈ 9 mm）
static void hitmap(const char *path, int (*hit)(int, int), const uint32_t *colors, int ncolors)
{
    for (int y = 0; y < W; y++)
        for (int x = 0; x < W; x++) {
            int h = hit(x, y);
            if (h < 0 || h >= ncolors || !colors[h]) continue;
            uint16_t c = s_fb[y * W + x];
            int r = ((c >> 11) & 0x1F) << 3, g = ((c >> 5) & 0x3F) << 2, b = (c & 0x1F) << 3;
            uint32_t k = colors[h];
            r = (r + (int)(k >> 16 & 0xFF)) / 2;
            g = (g + (int)(k >> 8 & 0xFF)) / 2;
            b = (b + (int)(k & 0xFF)) / 2;
            s_fb[y * W + x] = (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
        }
    write_png(path);
}

// 每种结果的最大内切正方形边长（粗量：在热区内找最大的 a，使某个 a×a 正方形全在同一结果里且在圆内）
static void hit_sizes(const char *what, int (*hit)(int, int), int n)
{
    static int sq[W][W];
    for (int h = 0; h < n; h++) {
        int best = 0;
        for (int y = 0; y < W; y++)
            for (int x = 0; x < W; x++) {
                float dx = x + 0.5f - W / 2.0f, dy = y + 0.5f - W / 2.0f;
                bool in = dx * dx + dy * dy <= (W / 2.0f) * (W / 2.0f) && hit(x, y) == h;
                if (!in) { sq[y][x] = 0; continue; }
                int a = x && y ? sq[y - 1][x] : 0, b = x ? sq[y][x - 1] : 0, c = x && y ? sq[y - 1][x - 1] : 0;
                int m = a < b ? a : b;
                if (c < m) m = c;
                sq[y][x] = m + 1;
                if (sq[y][x] > best) best = sq[y][x];
            }
        printf("%s 热区 %d：最大正方形 %d px（%.1f mm）\n", what, h, best, best / 10.5);
    }
}

static int home_hit(int x, int y) { return menu_home_hit(x, y); }
// 配色圆点按段交替两种颜色（第几套 = MENU_HIT_PAL_DOT + k），看得出每段多宽
static int pick_hit(int x, int y)
{
    int h = menu_pick_hit(x, y);
    return h >= MENU_HIT_PAL_DOT ? MENU_HIT_PAL_DOT + ((h - MENU_HIT_PAL_DOT) & 1) : h;
}

#include "pick_nav.h"   // 选择页配色胶囊的位置、热区
#include "misc/lv_text_private.h"   // lv_text_encoded_next：查类名的字在不在字体里
#ifdef __APPLE__
#include <malloc/malloc.h>   // malloc_zone_statistics：量选择页占多少内存
#endif

// 选择页拖动的关键帧（main/menu.c 的 menu_pick_press/drag/release，和 app.c 触摸层喂的一样）：
// 汽车停在 C21 → 横拖一半 → 往左甩翻到 C22 → 竖拖一半 → 往上甩换到下一类 → 到头往右拖的回弹。
// 时间用 s_tick（毫秒），每 16 ms 一帧喂一次位置，动画由 lv_timer_handler 推。
static void drag_to(int x0, int y0, int x1, int y1, int ms)
{
    for (int t = 16; t <= ms; t += 16) {
        s_tick += 16;
        menu_pick_drag(x0 + (x1 - x0) * t / ms, y0 + (y1 - y0) * t / ms, s_tick);
        lv_timer_handler();
    }
}

static void settle_anim(void)
{
    for (int i = 0; i < 30; i++) {   // 480 ms，吸附动画最多 250 ms
        s_tick += 16;
        lv_timer_handler();
    }
    render();
}

static int render_pick_drag(const char *out)
{
    char path[512];
    int n = 0;
    // 分类名每个字都要在 font_cnb_24 里（共用字体不改，缺了就得换字或重出字体）
    static const char *const extra[] = {"配色 0123456789/"};   // 胶囊里的字
    for (int m = 0; m <= g_app_count; m++)
        for (int g = 0; g < (m == g_app_count ? 1 : dial_group_count(m)); g++) {
            const char *s = m == g_app_count ? extra[g] : dial_group_name(m, g);
            uint32_t i = 0;
            while (s[i]) {
                uint32_t c = lv_text_encoded_next(s, &i);
                lv_font_glyph_dsc_t dsc;
                if (!lv_font_get_glyph_dsc(&font_cnb_24, &dsc, c, 0)) printf("选择页：「%s」的 U+%04X 不在 font_cnb_24 里\n", s, (unsigned)c);
                if (!lv_font_get_glyph_dsc(&font_cn_20, &dsc, c, 0)) printf("选择页：「%s」的 U+%04X 不在 font_cn_20 里\n", s, (unsigned)c);
            }
        }
#ifdef __APPLE__
    thumb_free_all();
    malloc_statistics_t m0, m1;
    malloc_zone_statistics(NULL, &m0);
#endif
    lv_obj_t *box = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, W, W);
    int c21 = -1;
    for (int d = 0; d < g_apps[2].dial_count; d++) {
        const dial_code_t *c = dial_code_get(2, d);
        if (c && strcmp(c->code, "C21") == 0) c21 = d;
    }
    menu_pick_create(box, 2, c21);
    struct { const char *name; } shot[] = {{"0_start"}, {"1_hhalf"}, {"2_hflip"}, {"3_vhalf"}, {"4_vflip"}, {"5_edge"}};
#define SHOT(k)                                                                         \
    do {                                                                                \
        render();                                                                       \
        snprintf(path, sizeof path, "%s/menu_pick_drag_%s.png", out, shot[k].name);    \
        write_png(path);                                                                \
        const dial_code_t *c_ = dial_code_get(2, menu_pick_dial());                     \
        printf("拖动关键帧 %s：中间 %s\n", shot[k].name, c_ ? c_->code : "?");          \
        n++;                                                                            \
    } while (0)
    SHOT(0);
#ifdef __APPLE__
    malloc_zone_statistics(NULL, &m1);   // 量的是这台电脑上的 malloc（64 位指针），设备上对象会小一些
    printf("选择页内存：共 %zu B，其中预览图 5 × %d B，对象和文字 %zu B\n", m1.size_in_use - m0.size_in_use,
           THUMB_PX * THUMB_PX * 2, m1.size_in_use - m0.size_in_use - 5 * THUMB_PX * THUMB_PX * 2);
#endif
    // 横拖：手指往左 16 + 106 px（过了认方向的 16 px 后正好半页），停住出图，再往左甩一下松手
    menu_pick_press();
    drag_to(0, 0, -122, 0, 240);
    SHOT(1);
    drag_to(-122, 0, -150, 0, 32);
    menu_pick_release(s_tick);
    settle_anim();
    SHOT(2);
    // 竖拖：手指往上 16 + 125 px（半页），再往上甩
    menu_pick_press();
    drag_to(0, 0, 0, -141, 240);
    SHOT(3);
    drag_to(0, -141, 0, -170, 32);
    menu_pick_release(s_tick);
    settle_anim();
    SHOT(4);
    // 新类停在第一个：往右拖（要上一个）只按 1/3 走，松手弹回
    menu_pick_press();
    drag_to(0, 0, 160, 0, 240);
    SHOT(5);
    menu_pick_release(s_tick);
    settle_anim();
    {
        const dial_code_t *c = dial_code_get(2, menu_pick_dial());
        printf("拖动：到头松手后中间 %s（应该没变）\n", c ? c->code : "?");
    }
#undef SHOT
    lv_obj_delete(box);

    // 配色胶囊：C21（3 套，现在第 2 套）→ 点胶囊（按下反馈那一帧、120 ms 后）→ 点第 1 个圆点；
    // M03（11 套）；只有一套配色的表盘（不出胶囊）。点按照 app.c 的 menu_tap 处理：胶囊 = 下一套，圆点 = 那一套
#define PSHOT(nm, now)                                                                     \
    do {                                                                                   \
        if (now) {   /* 不推时间：按下反馈还亮着 */                                       \
            lv_obj_update_layout(lv_screen_active());                                      \
            lv_refr_now(NULL);                                                             \
        } else render();                                                                   \
        snprintf(path, sizeof path, "%s/menu_pal_%s.png", out, nm);                        \
        write_png(path);                                                                   \
        const dial_t *t_ = g_apps[menu_pick_mode()].dials[menu_pick_dial()];               \
        printf("配色关键帧 %s：%s 配色 %d/%d\n", nm, t_->name, t_->pal ? *t_->pal + 1 : 1, \
               t_->pal ? t_->pal_n : 1);                                                   \
        n++;                                                                               \
    } while (0)
    box = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, W, W);
    menu_pick_create(box, 2, c21);
    const dial_t *sw = g_apps[2].dials[c21];
    int keep = *sw->pal;
    *sw->pal = 1;
    menu_pick_refresh();
    PSHOT("3pal", false);
    int h = menu_pick_hit(UK_C, PICK_PAL_CAP_Y + PICK_PAL_CAP_H / 2);
    if (h != MENU_HIT_PAL) printf("配色：胶囊中间点到的是 %d，不是胶囊\n", h);
    *sw->pal = pick_pal_next(*sw->pal, sw->pal_n);
    menu_pick_refresh();
    menu_pick_flash();
    PSHOT("3pal_flash", true);
    PSHOT("3pal_after", false);
    h = menu_pick_hit(UK_C - pick_pal_seg(sw->pal_n), PICK_PAL_DOTS_Y);
    printf("配色：点左边第一个圆点 → 命中 %d（应为第 0 套）\n", h - MENU_HIT_PAL_DOT);
    *sw->pal = keep;
    lv_obj_delete(box);

    box = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, W, W);
    menu_pick_create(box, 0, 10);   // M03 moto_map，11 套
    const dial_t *mp = g_apps[0].dials[10];
    keep = *mp->pal;
    *mp->pal = 6;
    menu_pick_refresh();
    PSHOT("m03_11", false);
    *mp->pal = keep;
    lv_obj_delete(box);

    int single = -1;   // 汽车里第一个只有一套配色的主表盘
    for (int d = 0; d < g_apps[2].dial_count && single < 0; d++) {
        const dial_t *t = g_apps[2].dials[d];
        if (t->side == DIAL_MAIN && !(t->pal && t->pal_n >= 2)) single = d;
    }
    box = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, W, W);
    menu_pick_create(box, 2, single);
    PSHOT("single", false);
    if (menu_pick_hit(UK_C, PICK_PAL_CAP_Y + PICK_PAL_CAP_H / 2) != MENU_HIT_NONE) printf("配色：一套配色的表盘胶囊位置还能点\n");
#undef PSHOT
    lv_obj_delete(box);
    return n;
}

static int render_menu(const char *out, const char *only)
{
    if (only && !strstr("menu", only)) return 0;
    char path[512];
    int count = 0;
    lv_obj_t *scr = lv_screen_active();
    struct { const char *name; int mode, secs, permille; } homes[] = {
        {"home_boot_moto", 0, 2, 333},   // 开机倒数还剩 2 秒
        {"home_first", -1, -1, 0},        // 第一次开机，没存过模式
        {"home_car", 2, -1, 0},           // 从选择页长按回来
    };
    for (size_t i = 0; i < sizeof homes / sizeof homes[0]; i++) {
        lv_obj_t *box = lv_obj_create(scr);
        lv_obj_remove_style_all(box);
        lv_obj_set_size(box, W, W);
        menu_home_create(box, homes[i].mode);
        menu_home_countdown(homes[i].permille, homes[i].secs);
        render();
        snprintf(path, sizeof path, "%s/menu_%s.png", out, homes[i].name);
        write_png(path);
        count++;
        if (i == 0) {
            static const uint32_t col[3] = {0xFF7A1A, 0x2ED47A, 0x3DA5FF};
            snprintf(path, sizeof path, "%s/menu_home_hitmap.png", out);
            hitmap(path, home_hit, col, 3);
            hit_sizes("主页", home_hit, 3);
            count++;
        }
        lv_obj_delete(box);
    }
    struct { const char *name; int mode, dial, steps; } picks[] = {
        {"pick_moto_pixel", 0, 0, 0},
        {"pick_moto_map", 0, 10, 0},      // 11 套配色
        {"pick_bike_graph", 1, 4, 0},
        {"pick_car_12", 2, 11, 0},
        {"pick_car_last", 2, 8, -1},      // 从 C01（注册下标 8）往左翻一下，绕到 C71
        {"pick_moto_side", 0, 1, 0},      // 给侧页（天气）：停在第一个主表盘
        {"pick_car_sweep", 2, 2, 0},      // C21（car_sweep）：「21 / 71」，3 套配色「配色 1/3」
        {"pick_longest", 0, 0, 0},        // 编号 + 描述最宽的那个主表盘（下面量出来再填）
    };
    // 量每个主表盘「编号 描述」在 font_cnb_24 下的宽度，最宽的出一张图（menu.c 一行限 380 px，超了换行）
    int wmax = -1;
    for (int m = 0; m < g_app_count; m++)
        for (int d = 0; d < g_apps[m].dial_count; d++) {
            const dial_code_t *c = dial_code_get(m, d);
            if (!c || g_apps[m].dials[d]->side != DIAL_MAIN) continue;
            char t[128];
            snprintf(t, sizeof t, "%s %s", c->code, c->desc);
            lv_point_t sz;
            lv_text_get_size(&sz, t, &font_cnb_24, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            if (sz.x > wmax) {
                wmax = sz.x;
                picks[sizeof picks / sizeof picks[0] - 1].mode = m;
                picks[sizeof picks / sizeof picks[0] - 1].dial = d;
            }
        }
    {
        int m = picks[sizeof picks / sizeof picks[0] - 1].mode, d = picks[sizeof picks / sizeof picks[0] - 1].dial;
        const dial_code_t *c = dial_code_get(m, d);
        printf("选择页最宽描述：%s %s，%d px（一行限 380）\n", c->code, c->desc, wmax);
    }
    int64_t us = 0, worst = 0;
    int decoded = 0;
    for (size_t i = 0; i < sizeof picks / sizeof picks[0]; i++) {
        lv_obj_t *box = lv_obj_create(scr);
        lv_obj_remove_style_all(box);
        lv_obj_set_size(box, W, W);
        menu_pick_create(box, picks[i].mode, picks[i].dial);
        if (picks[i].steps) menu_pick_step(picks[i].steps);
        render();
        snprintf(path, sizeof path, "%s/menu_%s.png", out, picks[i].name);
        write_png(path);
        count++;
        if (i == 1) {
            // 进入 绿、前后 蓝、胶囊 橙、配色圆点 黄/紫 交替
            static const uint32_t col[7] = {0, 0x2ED47A, 0x3DA5FF, 0x3DA5FF, 0xFF7A1A, 0xFFD400, 0xB060FF};
            snprintf(path, sizeof path, "%s/menu_pick_hitmap.png", out);
            hitmap(path, pick_hit, col, 7);
            hit_sizes("选择页", pick_hit, 7);
            count++;
        }
        lv_obj_delete(box);
    }
    count += render_pick_drag(out);
    // 解码时间（电脑上，只看相对量；真机看串口日志 thumb: decode ... us）
    for (int i = 0; i < g_thumb_count; i++) {
        const thumb_t *t = &g_thumbs[i];
        struct timespec a, b;
        clock_gettime(CLOCK_MONOTONIC, &a);
        if (!thumb_get(t->mode, t->dial, t->pal)) continue;
        clock_gettime(CLOCK_MONOTONIC, &b);
        int u = (int)((b.tv_sec - a.tv_sec) * 1000000 + (b.tv_nsec - a.tv_nsec) / 1000);
        us += u;
        if (u > worst) worst = u;
        decoded++;
    }
    if (decoded) printf("预览图 %d 张，电脑上解码平均 %lld us，最慢 %lld us\n", decoded, (long long)(us / decoded), (long long)worst);

    // 长按进度环（app.c 同样的参数：半径 70、宽 8，0.3 秒起出现），按在就绪页 (300, 300)，走到 60%
    lv_obj_t *box = lv_obj_create(scr);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, W, W);
    g_apps[0].dials[0]->create(box);
    ride_state_t rs = connected;
    g_apps[0].dials[0]->update(&rs);
    lv_obj_t *ring = uk_arc(scr, 70, 8, 270, 360, 0x303030, 0xFFFFFF);
    lv_obj_set_style_arc_rounded(ring, true, LV_PART_INDICATOR);
    lv_obj_set_align(ring, LV_ALIGN_TOP_LEFT);
    lv_obj_set_pos(ring, 300 - 70, 300 - 70);
    uk_arc_set(ring, 600);
    render();
    snprintf(path, sizeof path, "%s/menu_longpress_ring.png", out);
    write_png(path);
    lv_obj_delete(ring);
    if (g_apps[0].dials[0]->destroy) g_apps[0].dials[0]->destroy();
    lv_obj_delete(box);
    return count + 1;
}

// ---- --replay：把 App 导出的协议日志按行喂给解析器，再渲染一个表盘（docs/phone-app-design.md 第 7 节）----
// 日志一行一条：[时:分:秒.毫秒 ]方向 文本。方向 > = 手机 → 仪表（喂进去），< = 仪表 → 手机（只认 G,LR，其余跳过）。
// 仪表 → 手机的 < G,LR,<t_ms>,<车速x10>,<来源>,<里程m>,<时长s>,<最高x10>,<踏频>,<心率>,<功率>,<平衡>（第 6.4 节）
// 当作「仪表自己测到的传感器状态」写回 st：车速和来源（来源是 speed_src_t：1 手机 2 CSC 3 OBD；车速 -1 = 没有）、
// 里程、时长、最高、踏频（-1 = 没连 CSC）、心率、功率（-1 = 没有）、平衡。<t_ms> 不用，时间看行首时间戳。
// 车速仲裁简化：G,LR 给的非手机车速 3 秒内（SPEED_CSC_TIMEOUT_MS）优先，过了才用 #v 的手机车速。
// > #SK,键,值 照 s3link.c 写进设置表 s3_cfg（不看有没有 #SH），改了模型参数（ride_model_key）就 ride_model_reset。
// 骑行模型和固件一样每秒跑一次（ride_zones_tick + ride_model_step，同 s3link_tick_locked），只在自行车模式的表盘上算；
// 换挡提示出现、消失时打印一行。
// 空行、; 开头的行跳过；文本以 [ 开头的是二进制包的摘要（'B' 'M'），预览没有它的内容，跳过。
// 时间戳决定「过期」：第一条记为 NOW，最后一条的时间就是截图时刻。没有时间戳的行按上一条的时间。
// 同时按日志时间每秒跑一次自动切页（main/autopage.c，和 app.c 同一套规则），打印切了什么。模拟人的操作用注释行：
//   ;@menu 1 / ;@menu 0   菜单打开、关上（P1）      ;@touch   这一刻碰了屏幕（P3）      ;@manual   手动切过表盘（P2）
// 指令在上一条消息的时刻生效。
static bool parse_ts(const char **p, int64_t *ms)
{
    int h, m, sec, n = 0, frac = 0, fd = 0;
    if (sscanf(*p, "%d:%d:%d%n", &h, &m, &sec, &n) != 3 || n < 5) return false;
    const char *q = *p + n;
    if (*q == '.')
        for (q++; isdigit((unsigned char)*q); q++)
            if (fd < 3) { frac = frac * 10 + (*q - '0'); fd++; }
    while (fd < 3) { frac *= 10; fd++; }
    *ms = ((int64_t)(h * 60 + m) * 60 + sec) * 1000 + frac;
    *p = q;
    return true;
}

// 'B' 摘要行：[B <栏> <编号> <宽>x<高> "<文字>"]（文字里 \" 是引号、\n 是换行）或 [B <栏> <编号> clear]。
// 认得就把文字存进 s_rimg（渲染时按 IMG_PX 画成 4 位灰度），返回 true；别的 [ 行返回 false
static bool replay_img(const char *txt)
{
    int slot, id, n = 0;
    if (sscanf(txt, "[B %d %d %n", &slot, &id, &n) != 2 || !n || slot < 0 || slot >= MN_IMG_SLOTS) return false;
    const char *p = txt + n;
    if (strncmp(p, "clear]", 6) == 0) {
        free(s_rimg[slot]);
        s_rimg[slot] = NULL;
        return true;
    }
    int w, h, k = 0;
    if (sscanf(p, "%dx%d %n", &w, &h, &k) != 2 || !k || p[k] != '"') return false;
    p += k + 1;
    char buf[512];
    size_t o = 0;
    for (; *p && *p != '"' && o < sizeof buf - 1; p++) {
        if (*p == '\\' && (p[1] == '"' || p[1] == 'n' || p[1] == '\\')) {
            p++;
            buf[o++] = *p == 'n' ? '\n' : *p;
        } else {
            buf[o++] = *p;
        }
    }
    if (*p != '"') return false;
    buf[o] = 0;
    free(s_rimg[slot]);
    s_rimg[slot] = strdup(buf);
    return true;
}

// 'M' 摘要行：[M <类型> <编号> <字节数> 字节 <说明>] b64=<整份载荷的 base64>（App B5 起在协议日志里带上整份 type 2/3/5
// 载荷，见 android/docs/B5.md）。解码后按固件同样的规则校验、解码（ride_map_feed）。不带 b64= 的旧日志跳过。
// 返回 1 喂进去了，0 不是 M 行，-1 是 M 行但没载荷或不合格
static int replay_bulk(const char *txt)
{
    int type, id, size;
    if (sscanf(txt, "[M %d %d %d", &type, &id, &size) != 3) return 0;
    const char *b = strstr(txt, "] b64=");
    if (!b || type < 2 || type > 5) return -1;
    b += 6;
    static const char A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t n = strlen(b), o = 0;
    uint8_t *d = malloc(n / 4 * 3 + 3);
    uint32_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < n && b[i] != '=' && b[i] != ' '; i++) {
        const char *c = strchr(A, b[i]);
        if (!c || !b[i]) { free(d); return -1; }
        acc = acc << 6 | (uint32_t)(c - A);
        bits += 6;
        if (bits >= 8) { bits -= 8; d[o++] = (acc >> bits) & 0xFF; }
    }
    int ok = (int)o == size && ride_map_feed((uint8_t)type, d, o) ? 1 : -1;
    if (ok < 0) fprintf(stderr, "replay: [M %d %d] 载荷 %zu 字节，不合格\n", type, id, o);
    free(d);
    return ok;
}

static size_t s_mem0;   // PREVIEW_MEM：建表盘前 malloc 在用的字节
static int replay_ex(const char *log, const char *want, const char *png, int pal)
{
    FILE *f = fopen(log, "r");
    if (!f) { perror(log); return 1; }
    // 表盘：「名字」或「模式序号/名字」（不同模式有同名表盘时用后者）
    int wm = -1;
    const char *wn = want;
    if (isdigit((unsigned char)want[0]) && want[1] == '/') { wm = want[0] - '0'; wn = want + 2; }
    int am = -1, ad = -1;
    for (int a = 0; a < g_app_count && am < 0; a++)
        for (int k = 0; k < g_apps[a].dial_count; k++)
            if ((wm < 0 || wm == a) && strcmp(g_apps[a].dials[k]->name, wn) == 0) { am = a; ad = k; break; }
    if (am < 0) { fprintf(stderr, "没有表盘 %s\n", want); fclose(f); return 2; }
    const dial_t *dial = g_apps[am].dials[ad];
    map_reset();   // 地图从空开始（全彩地图场景一个接一个放）

    ride_state_t st = {0};   // 同 ride_state_init 的初值
    st.prog_on = true;
    st.light_dist_m = -1;
    st.stat_max_kmh = -1;
    motonav_prog_reset(&st.prog);
    st.ui_mode = am;
    st.ui_dial = ad;
    st.req_mode = st.req_dial_mode = st.req_dial = -1;
    st.req_pal_mode = st.req_pal_dial = st.req_pal = -1;
    st.hdop = -1;
    st.gps_sats = st.gps_acc_m = st.asc_m = -1;
    st.climb_cs_wheel_m = -1;
    st.range_km = -1;
    st.smooth_pct = st.smooth_min = -1;
    st.grade_ahead = NAN;
    st.wbal_j = st.tgt_lo_w = st.tgt_hi_w = st.power_est_w = NAN;
    st.phone_connected = true;   // 日志就是连着时录的
    s3_cfg_t cfg;                // 设置键（#SK），同 s3link.c 的 s_cfg，开机是默认值
    s3cfg_defaults(&cfg);
    static ride_model_t rm;
    ride_model_reset(&rm, &cfg, 0);
    int64_t lr_spd = 0;          // 最近一条 G,LR 带非手机车速的时刻
    uint8_t shown = 0;           // 上一秒的 shift_dir，打印出现、消失用

    // 自动切页：从要渲染的表盘开始，菜单关着
    autopage_climb_t ac;
    autopage_climb_reset(&ac);
    int cur = ad, climb = -1, switches = 0;
    for (int k = 0; am == 1 && k < g_apps[1].dial_count; k++)
        if (strcmp(g_apps[1].dials[k]->name, "climb") == 0) climb = k;
    bool menu = false;
    int64_t touch = 0, stepped = NOW - 1000;
    int night = -1;
    for (int i = 0; i < MN_IMG_SLOTS; i++) { free(s_rimg[i]); s_rimg[i] = NULL; }
    s_scene = NULL;

    char *line = NULL;   // 'M' 行带整份载荷，可能几百 KB
    size_t line_cap = 0;
    int64_t t0 = -1, t = 0, wall = -1;   // wall：最后一行的日志时刻（当天毫秒）
    bool tm_seen = false;                // 收到过 #TM：仪表时钟对上了手机，渲染时按日志时刻显示
    int fed = 0, skipped = 0;
    static mn_msg_t m;
    static s3_msg_t e;
    while (getline(&line, &line_cap, f) > 0) {
        line[strcspn(line, "\r\n")] = 0;
        const char *p = line;
        while (*p == ' ') p++;
        if (strncmp(p, ";@", 2) == 0) {
            if (strncmp(p + 2, "menu ", 5) == 0) menu = p[7] == '1';
            else if (strncmp(p + 2, "touch", 5) == 0) touch = NOW + t;
            else if (strncmp(p + 2, "manual", 6) == 0) autopage_climb_manual(&ac);
            rp_printf("  %6.1f s  %s\n", t / 1000.0, p + 2);
            continue;
        }
        if (!*p || *p == ';') continue;
        int64_t ms;
        if (parse_ts(&p, &ms)) {
            wall = ms;
            if (t0 < 0) t0 = ms;
            if (ms < t0) ms += 24 * 3600 * 1000;   // 过了午夜
            t = ms - t0;
            while (*p == ' ') p++;
        }
        uk_now_ms = NOW + t;   // 全彩帧记收到的时刻（ride_map_feed），表盘按它判断帧旧不旧
        // 这一条之前的每一秒（用上一条之后的状态）跑自动切页
        for (; stepped + 1000 <= NOW + t; stepped += 1000) {
            int64_t q = stepped + 1000;
            ride_zones_tick(&cfg, &st);
            ride_model_step(&rm, &cfg, &st, am == 1, q);
            if (st.model_on && st.shift_dir != shown) {
                if (st.shift_dir)
                    rp_printf("  %6.1f s  换挡提示出现：%s %dx%d · %d（当前 %dx%d，踏频 %.0f）\n", (q - NOW) / 1000.0,
                           st.shift_dir == 1 ? "换重" : "换轻", st.shift_f, st.shift_r, st.tgt_cad, st.gear_f, st.gear_r,
                           st.cadence_rpm);
                else
                    rp_printf("  %6.1f s  换挡提示消失\n", (q - NOW) / 1000.0);
                shown = st.shift_dir;
            }
            uint8_t cs = climb_view_live(&st, q) ? st.climb_state : 0;
            bool may = autopage_may(menu, false, q, touch);
            int to;
            int a = autopage_climb_step(&ac, cs, q, am == 1, cur, climb, g_apps[am].dials[cur]->side == DIAL_MAIN, may, &to);
            if (a != AUTOPAGE_NONE) {
                rp_printf("  %6.1f s  自动切页：%s → %s（%s）\n", (q - NOW) / 1000.0, g_apps[am].dials[cur]->name,
                       g_apps[am].dials[to]->name, a == AUTOPAGE_TO_CLIMB ? "坡起点" : "登顶 10 秒或爬坡结束");
                cur = to;
                switches++;
            }
        }
        char dir = *p;
        if ((dir != '>' && dir != '<') || p[1] != ' ') { skipped++; continue; }
        const char *txt = p + 2;
        int64_t now = NOW + t;
        if (dir == '>' && strncmp(txt, "#TM,", 4) == 0) tm_seen = true;
        if (dir == '<' && strncmp(txt, "G,LR,", 5) == 0) {
            long long tm;
            int v, src, trip, dur, mx, cad, hr, pw, bal;
            if (sscanf(txt + 5, "%lld,%d,%d,%d,%d,%d,%d,%d,%d,%d", &tm, &v, &src, &trip, &dur, &mx, &cad, &hr, &pw, &bal) != 10) {
                skipped++;
                continue;
            }
            if (v >= 0 && src > SPD_NONE && src <= SPD_OBD) {
                st.speed_kmh = v / 10.0f;
                st.speed_src = (speed_src_t)src;
                st.speed_ms = now;
                if (src != SPD_PHONE) lr_spd = now;
            }
            st.trip_km = trip / 1000.0f;
            st.ride_s = (uint32_t)dur;
            st.max_kmh = mx / 10.0f;
            st.csc_connected = cad >= 0;
            st.cadence_rpm = cad >= 0 ? cad : 0;
            st.has_hr = hr >= 0;
            st.hr_bpm = hr >= 0 ? hr : 0;
            st.has_power = pw >= 0;
            st.power_w = pw >= 0 ? pw : 0;
            st.power_bal = bal >= 0 ? bal : 0;
            fed++;
            continue;
        }
        if (dir == '>' && txt[0] == '[') {   // 'B' 摘要：> [B 栏 编号 宽x高 "文字"] / > [B 栏 编号 clear]；'M' 见 replay_bulk
            int mb = replay_bulk(txt);
            if (mb > 0) st.map_seq = s_map.seq;
            if (mb > 0 || (!mb && replay_img(txt))) fed++;
            else skipped++;
            continue;
        }
        if (dir == '<') { skipped++; continue; }
        size_t n = strlen(txt);
        if (s3ext_is_ext((const uint8_t *)txt, n)) {
            s3ext_parse((const uint8_t *)txt, n, &e);
            st.phone_msg_ms = now;
            s3ext_apply(&st, &e, now);
            if (e.kind == S3_SET) {   // s3link.c on_set
                int k = s3cfg_find(e.key);
                if (k >= 0 && s3cfg_set(&cfg, k, e.val) && ride_model_key(k)) ride_model_reset(&rm, &cfg, ride_model_habit(&rm));
            }
            // #SP 改的是本表盘的配色：create 之前写进配色变量（框架 app.c 同样做）
            if (e.kind == S3_PAL && e.mode == am && e.dial == ad && dial->pal && e.pal < dial->pal_n) *dial->pal = e.pal;
        } else {
            motonav_parse_text((const uint8_t *)txt, n, &m);
            phone_apply(&st, &m, now);
            // 同 ble.c：C 清图片栏 0–2，进巡航清 0–1
            for (int i = 0; i <= 2; i++)
                if ((m.kind == MN_CLEAR || (m.kind == MN_CRUISE && m.on && st.cruise && !st.nav_active && i <= 1)) && s_rimg[i]) {
                    free(s_rimg[i]);
                    s_rimg[i] = NULL;
                    st.img_seq[i]++;
                }
            if (m.kind == MN_CLEAR || m.kind == MN_GHOST_OFF) {   // 同 ble.c：#o、C 清原路线（type 4）
                if (s_map.ghost_buf) free(s_map.ghost_buf);
                s_map.ghost_buf = NULL;
                s_map.have_ghost = false;
                st.map_seq = ++s_map.seq;
            }
            // 车速：手机来源（ble.c 的仲裁简化：G,LR 的传感器车速 3 秒内优先）
            if ((m.kind == MN_POS || m.kind == MN_SPEED) && now - lr_spd > SPEED_CSC_TIMEOUT_MS) {
                st.speed_kmh = m.speed_kmh;
                st.speed_src = SPD_PHONE;
                st.speed_ms = now;
                if (st.speed_kmh > st.max_kmh) st.max_kmh = st.speed_kmh;
                speed_hist_add(&s_hist, st.speed_kmh, now);   // 手机 1 Hz 发车速，当作每秒那拍
            }
        }
        // 日夜（app.c night_tick）：nig 和 #n 合成的值变的那一刻，把日夜表盘的配色切过去
        st.night_cfg = (uint8_t)cfg.v[S3K_NIG];
        int nn = s3ext_night(st.night_cfg, st.night_known, st.night_phone);
        if (nn >= 0 && nn != night) {
            night = nn;
            int np = night_skin_pal(dial, nn);
            if (np >= 0) *dial->pal = np;
            rp_printf("  %6.1f s  日夜：%s%s\n", t / 1000.0, nn ? "夜间" : "白天", np >= 0 ? "（本表盘换配色）" : "");
        }
        fed++;
    }
    fclose(f);
    free(line);
    uk_now_ms = NOW + t;
    // 仪表时钟：日志里收到过 #TM 就是手机的时刻（同日志时间戳），剩余时间这类按时钟算的读数才对得上 #e 的到达时刻
    struct tm keep_now = preview_now;
    if (tm_seen && wall >= 0) {
        preview_now.tm_hour = (int)(wall / 3600000 % 24);
        preview_now.tm_min = (int)(wall / 60000 % 60);
        preview_now.tm_sec = (int)(wall / 1000 % 60);
    }
#ifdef __APPLE__
    if (getenv("PREVIEW_MEM")) {
        render();   // 先把日志喂完后 LVGL 自己的缓存、临时块都定下来，只量表盘
        malloc_statistics_t mm;
        malloc_zone_statistics(NULL, &mm);
        s_mem0 = mm.size_in_use;
    }
#endif
    lv_obj_t *box = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(box);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(box, W, W);
    if (pal >= 0 && dial->pal && pal < dial->pal_n) *dial->pal = pal;   // 全彩地图场景：指定配色，盖过日志里的日夜、#SP
    dial->create(box);
    dial->update(&st);
    // 跟手换表盘出图（G15）：PREVIEW_SWIPE=表盘名:dx，同 app.c swipe_begin —— 这个表盘截图，建另一个表盘再截图，
    // 两张按手指拖了 dx 的位置摆（dx < 0 往左拖、新表盘从右边进来）
    const char *swe = getenv("PREVIEW_SWIPE");
    if (swe && strchr(swe, ':')) {
        char nm[32];
        snprintf(nm, sizeof nm, "%.*s", (int)(strchr(swe, ':') - swe), swe);
        int dx = atoi(strchr(swe, ':') + 1), dir = dx < 0 ? -1 : 1;
        const dial_t *nd = NULL;
        for (int a2 = 0; a2 < g_app_count && !nd; a2++)
            for (int k = 0; k < g_apps[a2].dial_count; k++)
                if (strcmp(g_apps[a2].dials[k]->name, nm) == 0) nd = g_apps[a2].dials[k];
        render();
        lv_draw_buf_t *b0 = uk_snap(box);
        if (dial->destroy) dial->destroy();
        lv_obj_clean(box);
        if (nd) {
            nd->create(box);
            nd->update(&st);
            render();
        }
        lv_draw_buf_t *b1 = uk_snap(box);
        lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_t *i0 = lv_image_create(lv_screen_active()), *i1 = lv_image_create(lv_screen_active());
        lv_image_set_src(i0, b0);
        lv_image_set_src(i1, b1);
        lv_obj_set_x(i0, dx);
        lv_obj_set_x(i1, dx - dir * W);
        rp_printf("replay: 跟手换表盘 %s → %s，dx %d，截图 %s\n", dial->name, nd ? nd->name : "?", dx, b0 && b1 ? "成功" : "失败");
    }
#ifdef __APPLE__
    if (getenv("PREVIEW_MEM")) {   // 表盘对象占多少（G15 内存估计）：建之前到画完之后 malloc 多了多少，主机 64 位指针
        malloc_statistics_t mm;
        malloc_zone_statistics(NULL, &mm);
        rp_printf("replay: 表盘内存 %s %zu B（主机）\n", dial->name, mm.size_in_use - s_mem0);
    }
#endif
    // 特效出图（G13）：PREVIEW_FX=wp:毫秒 / arr:毫秒，放到那一刻的画面
    const char *fxe = getenv("PREVIEW_FX");
    if (fxe) {
        const char *c = strchr(fxe, ':');
        fx_start(box, strncmp(fxe, "arr", 3) == 0 ? FX_ARRIVE : FX_WAYPOINT, &st);
        s_tick += c ? (uint32_t)atoi(c + 1) : 0;
        dial->update(&st);   // 同 app.c：特效期间表盘照常 update，地图叠加和抬头元素藏起来
    }
    // 弹出层（配对 > 来电 > 通知）该显示就盖在表盘上，同 app.c
    const char *popk = st.pair_state ? "配对" : popup_call_active(&st) ? "来电" : popup_note_active(&st) ? "通知" : NULL;
    lv_obj_t *pop = NULL;
    if (popk) {
        pop = popup_create(lv_screen_active());
        popup_update(pop, &st, 0, false);
    }
    render();
    write_png(png);
    preview_now = keep_now;
    rp_printf("replay: fed %d, skipped %d, %.1f s -> %s (%d/%d %s)\n", fed, skipped, t / 1000.0, png, am, ad, dial->name);
    if (strcmp(s_mapstyle, "G,MS,0") != 0) {
        const mapfc_t *fc = &s_map.fc;
        rp_printf("replay: %s\n", s_mapstyle);
        if (fc->have) {
            // 视角号（fmt 2 比这个）：从 G,MS 的字段重算，同 uk_map.c report_style
            s3_mapstyle_t ms = {0};
            unsigned c[8];
            int mpx, fl;
            uint16_t gtok = 0;
            if (sscanf(s_mapstyle + 5, "%*u,%d,%d,%d,%d,%d,%d,%d,%d,%x,%x,%x,%x,%x,%x,%x,%x,%d,%d,%d,%d", &ms.x, &ms.y, &ms.w, &ms.h,
                       &ms.clip_r, &ms.car_x, &ms.car_y, &mpx, &c[0], &c[1], &c[2], &c[3], &c[4], &c[5], &c[6], &c[7], &ms.route_w,
                       &ms.edge_w, &ms.passed_w, &fl) == 20) {
                ms.m_px = mpx / 100.0f;
                ms.show_passed = fl & 1;
                ms.dest = fl & 2;
                gtok = s3ext_mapstyle_gtok(&ms);
            }
            rp_printf("replay: 全彩帧 %ux%u %s 样式号 %u 收到于 %.1f s，地图画的是%s%s\n", fc->h.w, fc->h.h,
                   fc->h.fmt == MAPFC_FMT_CLS4_DEFLATE ? "4 位类别" : fc->h.fmt == MAPFC_FMT_MIX8_DEFLATE ? "8 位混色" : "8 位", fc->h.tok, (fc->t_ms - NOW) / 1000.0,
                   mapfc_usable(fc, (uint16_t)atoi(s_mapstyle + 5), gtok, st.pos_frame, st.pos_x, st.pos_y, uk_now_ms) == MAPFC_OK
                       ? "全彩帧" : "四色底图",
                   s_map.fc_old.have ? "，上一帧还留着" : "");
        }
        if (s_map_asks || s_map_releases) rp_printf("replay: 放掉四色底图 %d 次，要四色底图 %d 次\n", s_map_releases, s_map_asks);
    }
    if (popk) rp_printf("replay: 弹出层 %s\n", popk);
    if (switches) rp_printf("replay: 自动切页 %d 次，结束时在 %s\n", switches, g_apps[am].dials[cur]->name);
    if (s_rp_quiet) {   // 场景里放的：收拾干净，后面的场景照旧
        if (pop) lv_obj_delete(pop);
        if (dial->destroy) dial->destroy();
        lv_obj_delete(box);
        map_reset();
        for (int i = 0; i < MN_IMG_SLOTS; i++) { free(s_rimg[i]); s_rimg[i] = NULL; }
        speed_hist_reset(&s_hist);
    }
    return 0;
}

static int replay(const char *log, const char *want, const char *png) { return replay_ex(log, want, png, -1); }

// ---- 全彩地图场景（评审看真地图用）----
// test/vectors/fcmap/<表盘名>[_p<配色>]_<场景>.log：模拟器录的 fmt 2 协议日志，截到这个场景那一刻（只留最后两帧全彩、最后一张四色底图和路线）。
// 有这个文件的表盘（用了 uk_map 的地图表盘）每套配色各出一张 <模式>_<序号>_<名字>_fcmap_<场景>_p<配色>.png，
// 画法同 --replay（按日志最后一刻渲染）。普通场景不受影响（地图仍是空的，逐像素基准不变）
static const char *const FCMAP_SCENES[] = {"straight", "turn"};
// 配色之间地图区几何不同（视角号不同，C58 三套）时按配色分开录：先找 <名字>_p<配色>_<场景>.log
static bool fcmap_log(const dial_t *dial, const char *scene, int pal, char *path, size_t n)
{
    const char *me = __FILE__, *cut = strstr(me, "/tools/preview/preview.c");   // 仓库根
    if (!cut) return false;
    snprintf(path, n, "%.*s/test/vectors/fcmap/%s_p%d_%s.log", (int)(cut - me), me, dial->name, pal, scene);
    if (access(path, R_OK) == 0) return true;
    snprintf(path, n, "%.*s/test/vectors/fcmap/%s_%s.log", (int)(cut - me), me, dial->name, scene);
    return access(path, R_OK) == 0;
}

static int fcmap_render(const char *log, int a, const dial_t *dial, int pal, const char *png)
{
    char want[64];
    snprintf(want, sizeof want, "%d/%s", a, dial->name);
    int keep = dial->pal ? *dial->pal : 0;
    s_rp_quiet = true;
    int r = replay_ex(log, want, png, pal);
    s_rp_quiet = false;
    if (dial->pal) *dial->pal = keep;
    uk_now_ms = NOW;
    return r;
}

static int render_fcmap(int a, int k, const dial_t *dial, const char *out)
{
    int n = 0, pal_n = dial->pal && dial->pal_n >= 2 ? dial->pal_n : 1;
    char log[512], png[512];
    for (size_t j = 0; j < sizeof FCMAP_SCENES / sizeof FCMAP_SCENES[0]; j++) {
        for (int p = 0; p < pal_n; p++) {
            if (!fcmap_log(dial, FCMAP_SCENES[j], p, log, sizeof log)) continue;
            snprintf(png, sizeof png, "%s/%d_%d_%s_fcmap_%s_p%d.png", out, a, k, dial->name, FCMAP_SCENES[j], p);
            if (fcmap_render(log, a, dial, p, png) == 0) n++;
        }
    }
    return n;
}


// ---- --export：给 App 打包的表盘清单和预览图（tools/export_dials.sh）----
// 每个表盘挑一个不用点按、不用喂历史、有数据的场景（export_scene），
// 每套配色各出一张 <模式>_<序号>_p<配色>.png；清单 dials.json：模式、序号、名字、配色数、是不是侧页。
static bool plain_scene(const scene_t *sc)
{
    return !sc->taps && !sc->hist_min && !sc->before && !sc->clock.set && !sc->clock.mday && !sc->clock.wday;
}

// 先找点名给这个表盘、有数据的场景（名字不是 no*、*stale*、*shift*、*nophone*、*loading*：要正常行驶时的样子），再找通用的典型场景，最后随便一个能用的
// 主表盘一律先用演示全满场景（demos：点名给这个表盘的优先，再用模式通用的），侧页照旧
static const scene_t *export_scene(int a, const dial_t *dial)
{
    static const char *const typical[3] = {"cruise", "riding", "cruise"};
    for (int j = 0; j < demos[a].n; j++)
        if (demos[a].v[j].dial && strcmp(demos[a].v[j].dial, dial->name) == 0) return &demos[a].v[j];
    for (int j = 0; j < demos[a].n && dial->side == DIAL_MAIN; j++)
        if (!demos[a].v[j].dial) return &demos[a].v[j];
    for (int j = 0; j < scenes[a].n; j++) {
        const scene_t *sc = &scenes[a].v[j];
        if (plain_scene(sc) && sc->dial && strcmp(sc->dial, dial->name) == 0 && strncmp(sc->name, "no", 2) != 0 &&
            !strstr(sc->name, "stale") && !strstr(sc->name, "shift") && !strstr(sc->name, "nophone") && !strstr(sc->name, "loading"))
            return sc;
    }
    for (int j = 0; j < scenes[a].n && dial->side == DIAL_MAIN; j++) {
        const scene_t *sc = &scenes[a].v[j];
        if (!sc->dial && strcmp(sc->name, typical[a]) == 0) return sc;
    }
    for (int j = 0; j < scenes[a].n; j++) {
        const scene_t *sc = &scenes[a].v[j];
        if (plain_scene(sc) && (sc->dial ? strcmp(sc->dial, dial->name) == 0 : dial->side == DIAL_MAIN)) return sc;
    }
    return NULL;
}

static int export_dials(const char *out)
{
    char path[512];
    snprintf(path, sizeof path, "%s/dials.json", out);
    FILE *js = fopen(path, "w");
    if (!js) { perror(path); return 1; }
    fprintf(js, "{\n  \"version\": 1,\n  \"dials\": [\n");
    int n = 0;
    for (int a = 0; a < g_app_count && a < 3; a++) {
        for (int k = 0; k < g_apps[a].dial_count; k++) {
            const dial_t *dial = g_apps[a].dials[k];
            int pal_n = dial->pal && dial->pal_n >= 2 ? dial->pal_n : 1;
            fprintf(js, "%s    {\"mode\": %d, \"index\": %d, \"name\": \"%s\", \"palettes\": %d, \"side\": %s}", n++ ? ",\n" : "",
                    a, k, dial->name, pal_n, dial->side == DIAL_MAIN ? "false" : "true");
            const scene_t *sc = export_scene(a, dial);
            int keep = dial->pal ? *dial->pal : 0;
            char fclog[512];
            for (int p = 0; p < pal_n; p++) {
                if (dial->side == DIAL_MAIN && fcmap_log(dial, FCMAP_SCENES[0], p, fclog, sizeof fclog)) {   // 地图表盘：带全彩地图
                    snprintf(path, sizeof path, "%s/%d_%d_p%d.png", out, a, k, p);
                    if (fcmap_render(fclog, a, dial, p, path) == 0) continue;
                }
                if (dial->pal) *dial->pal = p;
                s_scene = sc;
                preview_now = preview_now_default;
                uk_now_ms = NOW;
                lv_obj_t *box = lv_obj_create(lv_screen_active());
                lv_obj_remove_style_all(box);
                lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_size(box, W, W);
                dial->create(box);
                speed_hist_reset(&s_hist);
                int64_t shift = sc && sc->hist_min ? feed_history(dial, sc) : 0;
                ride_state_t s = scene_state(sc ? &sc->s : &(ride_state_t){0});
                // 喂过历史时把各时间戳一起后移，不然 GPS、坡度、天气都算旧数据
                int64_t *ts[] = {&s.phone_msg_ms, &s.gps_ms, &s.grade_ms, &s.climb_ms, &s.wx_ms};
                for (size_t t = 0; shift && t < sizeof ts / sizeof ts[0]; t++)
                    if (*ts[t]) *ts[t] += shift;
                hist_sample(&s);
                dial->update(&s);
                render();
                snprintf(path, sizeof path, "%s/%d_%d_p%d.png", out, a, k, p);
                write_png(path);
                if (dial->destroy) dial->destroy();
                lv_obj_delete(box);
            }
            if (dial->pal) *dial->pal = keep;
        }
    }
    fprintf(js, "\n  ]\n}\n");
    fclose(js);
    printf("exported %d dials -> %s\n", n, out);
    return 0;
}

int main(int argc, char **argv)
{
    bool rp = argc == 5 && strcmp(argv[1], "--replay") == 0;   // preview --replay 日志 表盘 输出.png
    const char *out = rp ? "." : argc > 1 ? argv[1] : ".";
    const char *only = argc > 2 && argv[2][0] ? argv[2] : NULL;   // 只渲染名字含这个串的表盘
    if (!rp && strcmp(out, "--export") != 0) mkdir(out, 0755);

    lv_init();
    lv_tick_set_cb(tick_cb);
    lv_display_t *d = lv_display_create(W, W);
    lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
    static uint16_t buf[W * W];
    lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(d, flush_cb);

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    uk_now_ms = NOW;
    speed_hist_reset(&s_hist);
    if (rp) return replay(argv[2], argv[3], argv[4]);
    if (argc == 3 && strcmp(argv[1], "--export") == 0) return export_dials(argv[2]);

    int count = 0;
    for (int a = 0; a < g_app_count && a < 3; a++) {
        for (int k = 0; k < g_apps[a].dial_count; k++) {
            const dial_t *dial = g_apps[a].dials[k];
            if (only && !strstr(dial->name, only)) continue;
            for (int j = 0; j < scenes[a].n; j++) {
                const scene_t *sc = &scenes[a].v[j];
                if (sc->dial ? strcmp(sc->dial, dial->name) != 0 : dial->side != DIAL_MAIN) continue;
                s_scene = sc;
                preview_now = preview_now_default;
                if (sc->clock.set) {
                    preview_now.tm_hour = sc->clock.h;
                    preview_now.tm_min = sc->clock.m;
                    preview_now.tm_sec = sc->clock.s;
                }
                if (sc->clock.mday) {   // 12 月 1 日是星期二
                    preview_now.tm_mday = sc->clock.mday;
                    preview_now.tm_yday = 333 + sc->clock.mday;
                    preview_now.tm_wday = (sc->clock.mday + 1) % 7;
                }
                if (sc->clock.wday) preview_now.tm_wday = sc->clock.wday % 7;
                lv_obj_t *box = lv_obj_create(scr);
                lv_obj_remove_style_all(box);
                lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_size(box, W, W);
                if (sc->demo_route) feed_demo_route();
                dial->create(box);
                speed_hist_reset(&s_hist);
                if (sc->before) dial->update(sc->before);
                int64_t shift = sc->hist_min ? feed_history(dial, sc) : 0;
                ride_state_t s = scene_state(&sc->s);
                // 同导出：喂过历史时把各时间戳一起后移
                int64_t *ts[] = {&s.phone_msg_ms, &s.gps_ms, &s.grade_ms, &s.climb_ms, &s.wx_ms};
                for (size_t t = 0; shift && t < sizeof ts / sizeof ts[0]; t++)
                    if (*ts[t]) *ts[t] += shift;
                hist_sample(&s);
                dial->update(&s);
                s_req_picker = -2;
                for (int t = 0; t < sc->taps && dial->tap; t++)
                    dial->tap(sc->tap_x || sc->tap_y ? sc->tap_x : UK_C, sc->tap_x || sc->tap_y ? sc->tap_y : UK_C);
                if (sc->taps) dial->update(&s);
                if (s_req_picker != -2)
                    printf("%s/%s: tap (%d,%d) -> app_request_picker(%d)\n", dial->name, sc->name, sc->tap_x, sc->tap_y,
                           s_req_picker);
                render();
                if (sc->demo_route) map_reset();
                char path[512];
                snprintf(path, sizeof path, "%s/%d_%d_%s_%s.png", out, a, k, dial->name, sc->name);
                write_png(path);
                uk_now_ms = NOW;
                if (dial->destroy) dial->destroy();
                lv_obj_delete(box);
                count++;
            }
            if (dial->side == DIAL_MAIN) count += render_fcmap(a, k, dial, out);
        }
    }
    preview_now = preview_now_default;
    // 弹出层：盖在 pixel 导航页上（框架 app.c 里同样是表盘之上的一层）
    for (int j = 0; !only || strstr("popup", only); j++) {
        if (j >= (int)(sizeof popups / sizeof popups[0])) break;
        const scene_t *sc = &popups[j];
        s_scene = sc;
        lv_obj_t *box = lv_obj_create(scr);
        lv_obj_remove_style_all(box);
        lv_obj_set_size(box, W, W);
        g_apps[0].dials[0]->create(box);
        ride_state_t s = sc->s;
        g_apps[0].dials[0]->update(&s);
        lv_obj_t *pop = popup_create(scr);
        popup_update(pop, &s, sc->taps ? 0.6f : 0, false);   // taps：按住到 60%
        render();
        char path[512];
        snprintf(path, sizeof path, "%s/popup_%s.png", out, sc->name);
        write_png(path);
        lv_obj_delete(pop);
        lv_obj_delete(box);
        count++;
    }
    count += render_system(out, only);
    count += render_menu(out, only);
    printf("rendered %d png -> %s\n", count, out);
    return 0;
}
