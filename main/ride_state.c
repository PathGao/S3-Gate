#include "ride_state.h"
#include "speed_hist.h"
#include "s3link.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <assert.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <math.h>
#include <string.h>

static ride_state_t s_state;
static SemaphoreHandle_t s_mux;
static mn_img_t s_img[MN_IMG_SLOTS];
static speed_hist_t s_hist;   // 最近 5 分钟车速（speed_hist.h），同一把锁
static mn_map_t s_map;        // 底图、路线（PSRAM），s_map_mux 保护；表盘画的时候拿着
static SemaphoreHandle_t s_map_mux;

void ride_state_init(void)
{
    s_mux = xSemaphoreCreateMutex();
    s_map_mux = xSemaphoreCreateMutex();
    speed_hist_reset(&s_hist);
    s_state.prog_on = true;
    s_state.light_dist_m = -1;
    s_state.stat_max_kmh = -1;
    motonav_prog_reset(&s_state.prog);
    s_state.ui_mode = s_state.ui_dial = -1;
    s_state.req_mode = s_state.req_dial_mode = s_state.req_dial = -1;
    s_state.req_pal_mode = s_state.req_pal_dial = s_state.req_pal = -1;
    s_state.hdop = -1;
    s_state.gps_sats = s_state.gps_acc_m = s_state.asc_m = -1;
    s_state.climb_cs_wheel_m = -1;
    s_state.grade_ahead = NAN;
    s_state.gear = 0;            // 档位、续航：不知道
    s_state.range_km = -1;
    s_state.smooth_pct = s_state.smooth_min = -1;   // 平顺度：还没行驶过
    s_state.wbal_j = s_state.tgt_lo_w = s_state.tgt_hi_w = s_state.power_est_w = NAN;
    // 文字图片的收、显两块缓冲按需申请（ride_img_feed）：以前开机就给 16 栏各 2 × 16 KB = 512 KB，大部分栏用不到或者图很小
    motonav_img_reset(s_img);
}

static void lock(void)
{
    xSemaphoreTake(s_mux, portMAX_DELAY);
}

void ride_state_get(ride_state_t *out)
{
    lock();
    *out = s_state;
    xSemaphoreGive(s_mux);
}

void ride_state_update(void (*fn)(ride_state_t *s, void *ctx), void *ctx)
{
    lock();
    fn(&s_state, ctx);
    s_state.seq++;
    xSemaphoreGive(s_mux);
}

// 文字图片缓冲（PSRAM）的容量，下标同 s_img；收、显对调时容量跟着对调
static size_t s_img_cap_show[MN_IMG_SLOTS], s_img_cap_recv[MN_IMG_SLOTS];

// 一张新图要的接收缓冲：不够大就换一块正好大的（收的那块里还没收齐的内容丢掉没关系：新的一张从头收）
static bool img_room(const uint8_t *p, size_t n)
{
    if (n < 10 || p[0] != 'B' || p[1] >= MN_IMG_SLOTS) return true;   // 交给 motonav_img_feed 判
    int w = p[5] | p[6] << 8, h = p[7];
    size_t need = motonav_img_bytes(w, h);
    mn_img_t *im = &s_img[p[1]];
    if (!w || !h || !p[4] || need > MN_IMG_MAX || need <= s_img_cap_recv[p[1]]) return true;
    uint8_t *b = heap_caps_malloc(need, MALLOC_CAP_SPIRAM);
    if (!b) {
        ESP_LOGW("img", "文字图片第 %u 栏 %u 字节分配失败，丢这一片", p[1], (unsigned)need);
        return false;
    }
    heap_caps_free(im->recv);
    im->recv = b;
    im->recv_id = -1;   // 当成新的一张从头收
    s_img_cap_recv[p[1]] = need;
    return true;
}

size_t ride_img_bytes(void)
{
    size_t n = 0;
    for (int i = 0; i < MN_IMG_SLOTS; i++) n += s_img_cap_show[i] + s_img_cap_recv[i];
    return n;
}

void ride_img_feed(const uint8_t *p, size_t n)
{
    lock();
    if (!img_room(p, n)) {
        xSemaphoreGive(s_mux);
        return;
    }
    uint8_t *was = n >= 2 && p[1] < MN_IMG_SLOTS ? s_img[p[1]].recv : NULL;
    int slot = motonav_img_feed(s_img, p, n);
    if (slot >= 0 && was && s_img[slot].show == was) {   // 收齐对调了：容量跟着换
        size_t t = s_img_cap_show[slot];
        s_img_cap_show[slot] = s_img_cap_recv[slot];
        s_img_cap_recv[slot] = t;
    }
    if (slot >= 0) {
        s_state.img_seq[slot]++;
        s_state.seq++;
    }
    xSemaphoreGive(s_mux);
}

void ride_img_clear(int from, int to)
{
    lock();
    for (int i = from; i <= to && i < MN_IMG_SLOTS; i++) {
        if (s_img[i].w == 0) continue;
        motonav_img_clear(&s_img[i]);
        s_state.img_seq[i]++;
        s_state.seq++;
    }
    xSemaphoreGive(s_mux);
}

bool ride_img_get(int slot, uint8_t *dst, uint16_t *w, uint8_t *h)
{
    if (slot < 0 || slot >= MN_IMG_SLOTS) return false;
    lock();
    const mn_img_t *im = &s_img[slot];
    bool ok = im->w > 0;
    if (ok) {
        *w = im->w;
        *h = im->h;
        memcpy(dst, im->show, motonav_img_bytes(im->w, im->h));
    }
    xSemaphoreGive(s_mux);
    return ok;
}

void ride_hist_get(speed_hist_t *out)
{
    lock();
    *out = s_hist;
    xSemaphoreGive(s_mux);
}

speed_hist_t *ride_hist_locked(void) { return &s_hist; }

void *ride_map_alloc(size_t n)
{
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (!p)
        ESP_LOGW("map", "PSRAM 不够：要 %u，剩 %u，最大块 %u", (unsigned)n,
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    return p;
}

void ride_map_free(void *p) { heap_caps_free(p); }

static void map_seq_fn(ride_state_t *s, void *ctx)
{
    s->map_seq = (uint8_t)(uintptr_t)ctx;
}

// type 5 全彩帧 fmt 1（8 位，老 App）：锁外校验（解压进 32 KB 环形缓冲，不占整张图），尺寸没变大就锁内原地解（估计几十毫秒，
// 表盘这时等锁），变大了锁外申请新的一块解好再换。不合格不回 K；PSRAM 不够也不回 K，表盘照画四色底图
static bool fc_feed8(const mapfc_head_t *hp, size_t n, int64_t t0)
{
    mapfc_head_t h = *hp;
    if (!mapfc_inflate(&h, NULL)) {
        ESP_LOGW("map", "全彩帧不合格（%u 字节），不回 K", (unsigned)n);
        return false;
    }
    int64_t t1 = esp_timer_get_time();
    size_t need = mapfc_bytes(&h);
    uint8_t *fresh = NULL;
    xSemaphoreTake(s_map_mux, portMAX_DELAY);
    mapfc_free(&s_map.fc_old, ride_map_free);   // 8 位不留上一帧
    bool grow = need > s_map.fc.cap;
    xSemaphoreGive(s_map_mux);
    if (grow) {   // 只有这个连接上第一帧或者帧变大时才走这里
        fresh = ride_map_alloc(need);
        if (!fresh) return false;
        mapfc_t tmp = {.px = fresh, .cap = need};
        if (!mapfc_store(&tmp, &h, t0 / 1000, ride_map_alloc, ride_map_free)) {
            ride_map_free(fresh);
            return false;
        }
        xSemaphoreTake(s_map_mux, portMAX_DELAY);
        uint8_t *old = s_map.fc.px;
        tmp.seq = s_map.fc.seq + 1;
        s_map.fc = tmp;
        s_map.seq++;
        xSemaphoreGive(s_map_mux);
        if (old) ride_map_free(old);
    } else {
        xSemaphoreTake(s_map_mux, portMAX_DELAY);
        bool ok = mapfc_store(&s_map.fc, &h, t0 / 1000, ride_map_alloc, ride_map_free);
        s_map.seq++;
        xSemaphoreGive(s_map_mux);
        if (!ok) return false;
    }
    int64_t t2 = esp_timer_get_time();
    ESP_LOGI("map", "全彩帧 %ux%u %u 色 方位 %u.%u° 倾角 %u，%u 字节，校验 %lld us，解码 %lld us%s，PSRAM 剩 %u", h.w, h.h,
             h.ncol, h.brg_x10 / 10, h.brg_x10 % 10, h.tilt, (unsigned)n, (long long)(t1 - t0), (long long)(t2 - t1),
             grow ? "（新申请）" : "（原地，锁内）", (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    return true;
}

// fmt 2（4 位类别）：上一帧（A8）的缓冲拿来解新帧（锁外解，表盘不等；解的这几十毫秒上一帧不画），解好了锁内换上：
// 现在这帧降为上一帧。常驻最多两帧 × (w×h/2)，530×530 两帧共 274 KB，和以前一帧 8 位一样。不合格不回 K
static bool fc_feed4(const mapfc_head_t *h, size_t n, int64_t t0)
{
    xSemaphoreTake(s_map_mux, portMAX_DELAY);
    mapfc_t tmp = {.px = s_map.fc_old.px, .cap = s_map.fc_old.cap};
    memset(&s_map.fc_old, 0, sizeof s_map.fc_old);
    xSemaphoreGive(s_map_mux);
    bool grow = mapfc_bytes(h) > tmp.cap;
    if (!mapfc_store(&tmp, h, t0 / 1000, ride_map_alloc, ride_map_free)) {
        ESP_LOGW("map", "全彩帧不合格或没内存（%u 字节），不回 K", (unsigned)n);
        if (tmp.px) {   // 缓冲留着下次用
            xSemaphoreTake(s_map_mux, portMAX_DELAY);
            if (!s_map.fc_old.px) {
                s_map.fc_old.px = tmp.px;
                s_map.fc_old.cap = tmp.cap;
                tmp.px = NULL;
            }
            xSemaphoreGive(s_map_mux);
            if (tmp.px) ride_map_free(tmp.px);
        }
        return false;
    }
    int64_t t1 = esp_timer_get_time();
    xSemaphoreTake(s_map_mux, portMAX_DELAY);
    tmp.seq = s_map.fc.seq + 1;
    mapfc_push(&s_map.fc, &s_map.fc_old, &tmp, ride_map_free);
    bool kept = s_map.fc_old.have;
    s_map.seq++;
    xSemaphoreGive(s_map_mux);
    ESP_LOGI("map", "全彩帧 %ux%u 4 位 %u 类 方位 %u.%u° 倾角 %u，%u 字节，解码 %lld us%s%s，PSRAM 剩 %u", h->w, h->h, h->ncol,
             h->brg_x10 / 10, h->brg_x10 % 10, h->tilt, (unsigned)n, (long long)(t1 - t0), grow ? "（新申请）" : "",
             kept ? "，留上一帧" : "", (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    return true;
}

static bool fc_feed(const uint8_t *p, size_t n)
{
    int64_t t0 = esp_timer_get_time();
    mapfc_head_t h;
    if (!mapfc_head(p, n, &h)) {
        ESP_LOGW("map", "全彩帧头不合格（%u 字节），不回 K", (unsigned)n);
        return false;
    }
    if (!(h.fmt == MAPFC_FMT_CLS4_DEFLATE ? fc_feed4(&h, n, t0) : fc_feed8(&h, n, t0))) return false;
    xSemaphoreTake(s_map_mux, portMAX_DELAY);
    uint8_t seq = s_map.seq;
    xSemaphoreGive(s_map_mux);
    ride_state_update(map_seq_fn, (void *)(uintptr_t)seq);
    return true;
}

void ride_map_fc_tick(int64_t now_ms, bool fc_ok, bool cls, bool drop_old)
{
    xSemaphoreTake(s_map_mux, portMAX_DELAY);
    int act = mapfc_hold_step(&s_map.hold, fc_ok, cls, s_map.px != NULL, now_ms);
    size_t freed = 0;
    if (act == MAPFC_HOLD_RELEASE && s_map.px) {
        freed = motonav_raster_bytes(&s_map.r);
        ride_map_free(s_map.px);
        s_map.px = NULL;   // have、r 留着：表盘照样知道底图在哪，只是画纯底色
    }
    if (drop_old && s_map.fc_old.px) {
        freed += s_map.fc_old.cap;
        mapfc_free(&s_map.fc_old, ride_map_free);
    }
    xSemaphoreGive(s_map_mux);
    if (act == MAPFC_HOLD_RELEASE)
        ESP_LOGI("map", "全彩帧连续 %d s 能用，放掉四色底图，PSRAM 剩 %u", MAPFC_RELEASE_MS / 1000,
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    else if (drop_old && freed)
        ESP_LOGD("map", "放掉上一帧 %u 字节", (unsigned)freed);
    if (act == MAPFC_HOLD_ASK) {
        ESP_LOGI("map", "全彩帧不能用、四色底图已放掉：向手机要（%s）", S3_MAP_REQ);
        s3link_send(S3_MAP_REQ);
    }
}

size_t ride_map_trim(int level)
{
    size_t freed = 0, raster = 0;
    xSemaphoreTake(s_map_mux, portMAX_DELAY);
    if (s_map.fc_old.px) {
        freed += s_map.fc_old.cap;
        mapfc_free(&s_map.fc_old, ride_map_free);
    }
    // 四色底图：只有手机认 G,MR（发过 fmt 2）才放，放掉后按 A4 的「放掉了」处理，地图表盘全彩帧不能用时会向手机要
    if (level >= 2 && s_map.px && s_map.fc.have && s_map.fc.h.fmt == MAPFC_FMT_CLS4_DEFLATE) {
        raster = motonav_raster_bytes(&s_map.r);
        ride_map_free(s_map.px);
        s_map.px = NULL;
        s_map.hold.released = true;
        s_map.hold.asked_ms = 0;
        freed += raster;
    }
    xSemaphoreGive(s_map_mux);
    if (freed)
        ESP_LOGI("map", "让内存（level %d）：放掉 %u 字节%s，PSRAM 剩 %u 最大块 %u", level, (unsigned)freed,
                 raster ? "（含四色底图）" : "", (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    return freed;
}

void ride_map_bytes(size_t *raster, size_t *fc, size_t *fc_old, size_t *route)
{
    xSemaphoreTake(s_map_mux, portMAX_DELAY);
    *raster = s_map.px ? motonav_raster_bytes(&s_map.r) : 0;
    *fc = s_map.fc.px ? s_map.fc.cap : 0;
    *fc_old = s_map.fc_old.px ? s_map.fc_old.cap : 0;
    *route = s_map.have_route ? (size_t)s_map.route.n * 5 + (size_t)s_map.route.lights * 11 : 0;   // 每点 4 字节位移 + 1 字节弯急
    if (s_map.have_ghost) *route += (size_t)s_map.ghost.n * 4;
    xSemaphoreGive(s_map_mux);
}

void ride_map_ghost_clear(void)
{
    xSemaphoreTake(s_map_mux, portMAX_DELAY);
    uint8_t *buf = s_map.ghost_buf;
    bool had = s_map.have_ghost;
    s_map.ghost_buf = NULL;
    s_map.have_ghost = false;
    if (had) s_map.seq++;
    uint8_t seq = s_map.seq;
    xSemaphoreGive(s_map_mux);
    if (buf) ride_map_free(buf);
    if (had) {
        ride_state_update(map_seq_fn, (void *)(uintptr_t)seq);
        ESP_LOGI("map", "原路线清掉");
    }
}

bool ride_map_feed(uint8_t type, const uint8_t *p, size_t n)
{
    if (type == 5) return fc_feed(p, n);
    int64_t t0 = esp_timer_get_time();
    mn_map_t part = {0};
    if (type == 3) {
        // 四色底图放掉了、又没在要（全彩帧正常，A4）：只校验、记头、回 K，不存像素
        xSemaphoreTake(s_map_mux, portMAX_DELAY);
        bool keep = mapfc_hold_keep4(&s_map.hold);
        xSemaphoreGive(s_map_mux);
        mn_raster_t r;
        if (!keep && motonav_raster_head(p, n, &r) && motonav_raster_decode(&r, NULL)) {
            r.rle = NULL;
            r.rle_n = 0;
            xSemaphoreTake(s_map_mux, portMAX_DELAY);
            if (s_map.px) ride_map_free(s_map.px);
            s_map.px = NULL;
            s_map.r = r;
            s_map.have = true;
            s_map.seq++;
            uint8_t seq = s_map.seq;
            xSemaphoreGive(s_map_mux);
            ride_state_update(map_seq_fn, (void *)(uintptr_t)seq);
            ESP_LOGI("map", "底图 %ux%u 只记头（全彩帧在用，四色底图放掉了），%u 字节", r.w, r.h, (unsigned)n);
            return true;
        }
    }
    bool ok = motonav_map_build(&part, type, p, n, ride_map_alloc);   // 解码在锁外，表盘照画旧的
    mn_raster_t r;
    if (!ok && type == 3 && motonav_raster_head(p, n, &r) && motonav_raster_decode(&r, NULL)) {
        // 数据没问题，是 PSRAM 放不下新旧两张（1000×1000 一张 250 KB）：先扔掉旧图再解。
        // 中间这几十毫秒地图对象隐藏，露出表盘底色
        xSemaphoreTake(s_map_mux, portMAX_DELAY);
        if (s_map.px) ride_map_free(s_map.px);
        s_map.px = NULL;
        s_map.have = false;
        s_map.seq++;
        xSemaphoreGive(s_map_mux);
        ESP_LOGW("map", "新旧两张底图放不下，先扔掉旧的");
        ok = motonav_map_build(&part, type, p, n, ride_map_alloc);
    }
    if (!ok) {
        ESP_LOGW("map", "type %u 不合格或没内存（%u 字节），不回 K", type, (unsigned)n);
        return false;
    }
    xSemaphoreTake(s_map_mux, portMAX_DELAY);
    motonav_map_swap(&s_map, &part, type);
    if (type == 3) mapfc_hold_got4(&s_map.hold);
    uint8_t seq = s_map.seq;
    xSemaphoreGive(s_map_mux);
    motonav_map_free(&part, ride_map_free);
    ride_state_update(map_seq_fn, (void *)(uintptr_t)seq);
    if (type == 3)
        ESP_LOGI("map", "底图 %ux%u %u mm/px，%u 字节，解码 %lld us，PSRAM 剩 %u", s_map.r.w, s_map.r.h, s_map.r.mpp_mm,
                 (unsigned)n, (long long)(esp_timer_get_time() - t0), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    else if (type == 4)
        ESP_LOGI("map", "原路线 %u 点，%u 字节", s_map.ghost.n, (unsigned)n);
    else
        ESP_LOGI("map", "路线 %u 点，%u 字节，算弯急 %lld us", s_map.route.n, (unsigned)n, (long long)(esp_timer_get_time() - t0));
    return true;
}

const mn_map_t *ride_map_lock(void)
{
    xSemaphoreTake(s_map_mux, portMAX_DELAY);
    return &s_map;
}

void ride_map_unlock(void) { xSemaphoreGive(s_map_mux); }
