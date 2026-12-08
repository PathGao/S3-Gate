#include "thumb.h"
#include "esp_timer.h"
#include "libs/tjpgd/tjpgd.h"
#include "misc/cache/instance/lv_image_cache.h"
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#define THUMB_ALLOC(n) heap_caps_malloc(n, MALLOC_CAP_SPIRAM)   // 一张 80 KB，放 PSRAM
// 预解码要给地图帧留的 PSRAM（最大连续块）：一帧 fmt 2 最大 640×512/2 = 160 KB
#define THUMB_RESERVE (160 * 1024)
#else
#define THUMB_ALLOC(n) malloc(n)
#endif

#if !LV_USE_TJPGD
#error "选择页预览图要 LV_USE_TJPGD（sdkconfig CONFIG_LV_USE_TJPGD=y，预览 tools/preview/lv_conf.h）"
#endif

typedef struct {
    int key;                     // mode<<16 | dial<<8 | pal，-1 = 空
    uint32_t used;               // 最近用到的次序，换掉最久没用的
    lv_image_dsc_t img;
    uint16_t *px;
} slot_t;

static slot_t s_slot[THUMB_CACHE];
static uint32_t s_clock;
static int s_last_us = -1;
static size_t (*s_reclaim)(int level);   // 分配失败时请别的模块让内存（app.c 设成 ride_map_trim）

void thumb_set_reclaim(size_t (*fn)(int level)) { s_reclaim = fn; }

#define THUMB_BYTES (THUMB_PX * THUMB_PX * 2)

// tjpgd 的输入：从内存里的 JPEG 读
typedef struct {
    const uint8_t *p;
    size_t left;
    uint16_t *dst;
} src_t;

static size_t in_fn(JDEC *jd, uint8_t *buf, size_t n)
{
    src_t *s = jd->device;
    if (n > s->left) n = s->left;
    if (buf) memcpy(buf, s->p, n);
    s->p += n;
    s->left -= n;
    return n;
}

// tjpgd 的输出：一块 24 位像素 → RGB565。LVGL 自带的 tjpgd 每像素按 B、G、R 顺序写（tjpgd.c 里标了 /*B*/ … /*R*/），
// 所以 c[2] 是红、c[0] 是蓝。按 RGB 读会红蓝对调（橙色变蓝）
static int out_fn(JDEC *jd, void *bitmap, JRECT *r)
{
    src_t *s = jd->device;
    const uint8_t *c = bitmap;
    for (int y = r->top; y <= r->bottom; y++) {
        if (y >= THUMB_PX) break;
        for (int x = r->left; x <= r->right; x++, c += 3) {
            if (x >= THUMB_PX) continue;
            s->dst[y * THUMB_PX + x] = (uint16_t)(((c[2] & 0xF8) << 8) | ((c[1] & 0xFC) << 3) | (c[0] >> 3));
        }
    }
    return 1;
}

// 解码一张到 px（THUMB_PX × THUMB_PX）。work 是 tjpgd 的 4 KB 工作区，两个线程各用各的
static bool decode(const thumb_t *t, uint16_t *px, uint32_t *work, size_t work_sz)
{
    src_t src = {t->jpg, t->len, px};
    JDEC jd;
    if (jd_prepare(&jd, in_fn, work, work_sz, &src) != JDR_OK || jd_decomp(&jd, out_fn, 0) != JDR_OK) return false;
    // JPEG 比 THUMB_PX 小（不该发生）时，剩下的部分涂黑
    for (int y = 0; y < THUMB_PX; y++)
        for (int x = 0; x < THUMB_PX; x++)
            if (x >= jd.width || y >= jd.height) px[y * THUMB_PX + x] = 0;
    return true;
}

static const thumb_t *find(int mode, int dial, int pal)
{
    for (int i = 0; i < g_thumb_count; i++) {
        const thumb_t *t = &g_thumbs[i];
        if (t->mode == mode && t->dial == dial && t->pal == pal) return t;
    }
    return NULL;
}

// ---- 预解码：选择页松手开始吸附时，翻过去以后新露出来的那几张在核 0 上先解好，吸附走完时直接拿来用 ----
#define PRE_N 3
#ifdef ESP_PLATFORM
typedef struct {
    int key;                     // -1 = 空
    volatile bool done;          // 后台解完（成功或失败）
    bool ok;
    const thumb_t *t;
    uint16_t *px;
} pre_t;

static pre_t s_pre[PRE_N] = {{-1}, {-1}, {-1}};
static TaskHandle_t s_pre_task;
static SemaphoreHandle_t s_pre_done;   // 每解完一张给一次

static void pre_task(void *arg)
{
    uint32_t *work = arg;   // 4 KB，和栈一起放 PSRAM：内部 RAM 只剩几 KB
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        for (int i = 0; i < PRE_N; i++) {
            pre_t *p = &s_pre[i];
            if (p->key < 0 || p->done) continue;
            p->ok = decode(p->t, p->px, work, 4096);
            p->done = true;
            xSemaphoreGive(s_pre_done);
        }
    }
}

// 预解码里有这张：等它解完，把它的内存换进缓存位（缓存位原来的内存留给预解码下次用）
static bool pre_take(int key, uint16_t **px)
{
    for (int i = 0; i < PRE_N; i++) {
        pre_t *p = &s_pre[i];
        if (p->key != key) continue;
        while (!p->done) xSemaphoreTake(s_pre_done, pdMS_TO_TICKS(20));
        p->key = -1;
        if (!p->ok) return false;
        uint16_t *t = *px;
        *px = p->px;
        p->px = t;
        return true;
    }
    return false;
}

static void pre_free(void)
{
    for (int i = 0; i < PRE_N; i++) {
        pre_t *p = &s_pre[i];
        while (p->key >= 0 && !p->done) xSemaphoreTake(s_pre_done, pdMS_TO_TICKS(20));
        free(p->px);
        p->px = NULL;
        p->key = -1;
    }
}

// 解完了没人要、或者空着的预解码槽：把内存还回去（缩略图分配失败时先让这些）
static size_t pre_free_idle(void)
{
    size_t n = 0;
    for (int i = 0; i < PRE_N; i++) {
        pre_t *p = &s_pre[i];
        if (!p->px || (p->key >= 0 && !p->done)) continue;
        free(p->px);
        p->px = NULL;
        p->key = -1;
        n += THUMB_BYTES;
    }
    return n;
}

void thumb_prefetch(int mode, int dial, int pal)
{
    int key = mode << 16 | dial << 8 | pal;
    // PSRAM 紧的时候不预解码（地图帧要接着收）：最大连续块要放得下这张再留 THUMB_RESERVE。碎片也按最大块算
    if (heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < THUMB_BYTES + THUMB_RESERVE) return;
    for (int i = 0; i < THUMB_CACHE; i++)
        if (s_slot[i].px && s_slot[i].key == key) return;   // 已经在缓存里
    pre_t *slot = NULL;
    for (int i = 0; i < PRE_N; i++) {
        if (s_pre[i].key == key) return;                   // 已经在解
        if (!slot && (s_pre[i].key < 0 || s_pre[i].done)) slot = &s_pre[i];   // 空位，或解完了没人要的
    }
    const thumb_t *t = find(mode, dial, pal);
    if (!slot || !t) return;
    if (!s_pre_task) {
        if (!s_pre_done) s_pre_done = xSemaphoreCreateCounting(PRE_N * 4, 0);
        uint32_t *work = heap_caps_malloc(4096, MALLOC_CAP_SPIRAM);
        if (!s_pre_done || !work ||
            xTaskCreatePinnedToCoreWithCaps(pre_task, "thumb", 3072, work, 3, &s_pre_task, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
            free(work);
            ESP_LOGW("thumb", "预解码任务起不来，退回现解");
            return;
        }
    }
    if (!slot->px) slot->px = THUMB_ALLOC(THUMB_BYTES);
    if (!slot->px) return;
    slot->t = t;
    slot->done = false;
    slot->key = key;
    xTaskNotifyGive(s_pre_task);
}
#else
static bool pre_take(int key, uint16_t **px) { return false; }
static void pre_free(void) {}
static size_t pre_free_idle(void) { return 0; }
void thumb_prefetch(int mode, int dial, int pal) {}
#endif

// 一张缩略图的内存。不够时先放预解码的空槽，再请地图让出上一帧、再让四色底图，每让一次重试一次；还不够才返回 NULL（选择页显示名字）
static uint16_t *px_alloc(void)
{
    uint16_t *p = THUMB_ALLOC(THUMB_BYTES);
    for (int step = 0; !p && step < 3; step++) {
#ifdef ESP_PLATFORM
        ESP_LOGW("thumb", "缩略图 %u 字节分配失败（第 %d 次），PSRAM 剩 %u 最大块 %u，先让内存再试", (unsigned)THUMB_BYTES, step + 1,
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
#endif
        size_t got = step == 0 ? pre_free_idle() : s_reclaim ? s_reclaim(step) : 0;
        if (got) p = THUMB_ALLOC(THUMB_BYTES);
    }
#ifdef ESP_PLATFORM
    if (!p) ESP_LOGW("thumb", "缩略图让过内存还是分配不了，这张显示名字");
#endif
    return p;
}

size_t thumb_bytes(void)
{
    size_t n = 0;
    for (int i = 0; i < THUMB_CACHE; i++) n += s_slot[i].px ? THUMB_BYTES : 0;
#ifdef ESP_PLATFORM
    for (int i = 0; i < PRE_N; i++) n += s_pre[i].px ? THUMB_BYTES : 0;
#endif
    return n;
}

const lv_image_dsc_t *thumb_cached(int mode, int dial, int pal)
{
    int key = mode << 16 | dial << 8 | pal;
    for (int i = 0; i < THUMB_CACHE; i++) {
        slot_t *s = &s_slot[i];
        if (s->px && s->key == key) {
            s->used = ++s_clock;
            return &s->img;
        }
    }
    return NULL;
}

void thumb_free_all(void)
{
    pre_free();
    for (int i = 0; i < THUMB_CACHE; i++) {
        slot_t *s = &s_slot[i];
        if (!s->px) continue;
        lv_image_cache_drop(&s->img);
        free(s->px);   // heap_caps_malloc 的内存也用 free 放
        memset(s, 0, sizeof *s);
    }
}

const lv_image_dsc_t *thumb_get(int mode, int dial, int pal)
{
    int key = mode << 16 | dial << 8 | pal;
    slot_t *old = &s_slot[0];
    for (int i = 0; i < THUMB_CACHE; i++) {
        slot_t *s = &s_slot[i];
        if (s->px && s->key == key) {
            s->used = ++s_clock;
            return &s->img;
        }
        if (!s->px || s->used < old->used) old = s;
        if (!s->px) break;
    }
    const thumb_t *t = find(mode, dial, pal);
    if (!t) return NULL;
    if (!old->px) old->px = px_alloc();
    if (!old->px) return NULL;
    old->key = -1;

    int64_t t0 = esp_timer_get_time();
    if (pre_take(key, &old->px)) {
        s_last_us = (int)(esp_timer_get_time() - t0);
#ifdef ESP_PLATFORM
        ESP_LOGI("thumb", "prefetched %d/%d/%d, waited %d us", mode, dial, pal, s_last_us);
#endif
    } else {
        static uint32_t work[1024];   // tjpgd 工作区 4 KB（LVGL 自己的 TJPGD 解码器也用 4 KB）
        if (!decode(t, old->px, work, sizeof work)) return NULL;
        s_last_us = (int)(esp_timer_get_time() - t0);
#ifdef ESP_PLATFORM
        ESP_LOGI("thumb", "decode %d/%d/%d %u B in %d us", mode, dial, pal, (unsigned)t->len, s_last_us);
#endif
    }

    old->key = key;
    old->used = ++s_clock;
    memset(&old->img, 0, sizeof old->img);
    old->img.header.magic = LV_IMAGE_HEADER_MAGIC;
    old->img.header.cf = LV_COLOR_FORMAT_RGB565;
    old->img.header.w = THUMB_PX;
    old->img.header.h = THUMB_PX;
    old->img.header.stride = THUMB_PX * 2;
    old->img.data = (const uint8_t *)old->px;
    old->img.data_size = THUMB_PX * THUMB_PX * 2;
    // 同一块内存换了内容：让 LVGL 的图片缓存（如果开了）丢掉旧的
    lv_image_cache_drop(&old->img);
    return &old->img;
}

int thumb_last_decode_us(void) { return s_last_us; }
