#include "perf.h"
#if CONFIG_S3GATE_PERF
#include <math.h>
#include <stdatomic.h>
#include <string.h>
#include "disp.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "perf";

// 假手指
static atomic_bool s_active, s_pressed;
static atomic_int s_x, s_y;

bool perf_touch(int *x, int *y, bool *pressed)
{
    if (!atomic_load(&s_active)) return false;
    *x = atomic_load(&s_x);
    *y = atomic_load(&s_y);
    *pressed = atomic_load(&s_pressed);
    return true;
}

// 统计：每秒一窗、每段一份
typedef struct {
    int frames, pushes, lat_n;
    int64_t px, sync, sync_max;
    int64_t draw, draw_max, wait, wait_max, push, push_max, lat, lat_max;
} acc_t;

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static acc_t s_win, s_phase;
static const char *s_name;
static int64_t s_win_t0, s_phase_t0, s_mark;

static void add(int64_t *sum, int64_t *mx, int64_t v)
{
    *sum += v;
    if (v > *mx) *mx = v;
}

void perf_draw(int64_t draw_us, int64_t wait_us, int px, int64_t sync_us)
{
    portENTER_CRITICAL(&s_mux);
    acc_t *a[2] = {&s_win, &s_phase};
    for (int i = 0; i < 2; i++) {
        a[i]->frames++;
        a[i]->px += px;
        add(&a[i]->sync, &a[i]->sync_max, sync_us);
        add(&a[i]->draw, &a[i]->draw_max, draw_us);
        add(&a[i]->wait, &a[i]->wait_max, wait_us);
    }
    portEXIT_CRITICAL(&s_mux);
}

void perf_push(int64_t push_us)
{
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&s_mux);
    int64_t lat = s_mark ? now - s_mark : -1;
    s_mark = 0;
    acc_t *a[2] = {&s_win, &s_phase};
    for (int i = 0; i < 2; i++) {
        a[i]->pushes++;
        add(&a[i]->push, &a[i]->push_max, push_us);
        if (lat >= 0) {
            a[i]->lat_n++;
            add(&a[i]->lat, &a[i]->lat_max, lat);
        }
    }
    portEXIT_CRITICAL(&s_mux);
}

static acc_t take(acc_t *a, int64_t *t0)
{
    portENTER_CRITICAL(&s_mux);
    acc_t r = *a;
    memset(a, 0, sizeof *a);
    portEXIT_CRITICAL(&s_mux);
    *t0 = esp_timer_get_time();
    return r;
}

#define MS(v) (int)((v) / 1000), (int)((v) / 100 % 10)

static void print(const char *what, const acc_t *a, int64_t dt_us)
{
    if (dt_us <= 0) dt_us = 1;
    int fps10 = (int)(a->pushes * 10000000LL / dt_us);
    int64_t f = a->frames ? a->frames : 1, p = a->pushes ? a->pushes : 1, l = a->lat_n ? a->lat_n : 1;
    char lat[48] = "";
    if (a->lat_n)
        snprintf(lat, sizeof lat, " lat %d.%d/%d.%d", MS(a->lat / l), MS(a->lat_max));
    ESP_LOGI(TAG, "%s[%s] fps %d.%d draw %d.%d/%d.%d wait %d.%d/%d.%d push %d.%d/%d.%d ms%s px %dk sync %d.%d/%d.%d (n=%d/%d)", what,
             s_name ? s_name : "-", fps10 / 10, fps10 % 10, MS(a->draw / f), MS(a->draw_max), MS(a->wait / f),
             MS(a->wait_max), MS(a->push / p), MS(a->push_max), lat, (int)(a->px / f / 1000), MS(a->sync / f), MS(a->sync_max), a->frames, a->pushes);
}

static void phase(const char *name)
{
    int64_t t0 = s_phase_t0;
    if (s_name) {
        acc_t a = take(&s_phase, &s_phase_t0);
        print("SUM", &a, esp_timer_get_time() - t0);
    }
    s_name = name;
    take(&s_phase, &s_phase_t0);
    take(&s_win, &s_win_t0);
}

static void stat_task(void *arg)
{
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (!s_name) continue;
        int64_t t0 = s_win_t0;
        acc_t a = take(&s_win, &s_win_t0);
        print("1s", &a, esp_timer_get_time() - t0);
    }
}

// ---- 假手指的动作 ----
static void finger(int x, int y, bool down)
{
    atomic_store(&s_x, x);
    atomic_store(&s_y, y);
    atomic_store(&s_pressed, down);
}

static void wait_ms(int ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }

// 按住从 (x0,y0) 匀速拖到 (x1,y1)，用 ms 毫秒，每 5 ms 挪一次
static void drag(int x0, int y0, int x1, int y1, int ms)
{
    int n = ms / 5 > 0 ? ms / 5 : 1;
    for (int i = 0; i <= n; i++) {
        finger(x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n, true);
        wait_ms(5);
    }
}

static void release(void)
{
    finger(atomic_load(&s_x), atomic_load(&s_y), false);
    portENTER_CRITICAL(&s_mux);
    s_mark = esp_timer_get_time();
    portEXIT_CRITICAL(&s_mux);
}

static void tap(int x, int y)
{
    finger(x, y, true);
    wait_ms(80);
    finger(x, y, false);
}

static int locked(int (*fn)(void))
{
    disp_lock(-1);
    int r = fn();
    disp_unlock();
    return r;
}

static void open_code(int code)
{
    disp_lock(-1);
    app_perf_open(code);
    disp_unlock();
}

static int locked_find(const char *name)
{
    disp_lock(-1);
    int c = app_perf_find(name);
    disp_unlock();
    return c;
}

static int find_map(void)
{
    disp_lock(-1);
    int c = app_perf_find("darkmap");
    if (c < 0) c = app_perf_find("junction");
    disp_unlock();
    return c;
}

#define CX 233
#define PY 164   // 选择页中间预览的圆心（menu.c PICK_Y）

static void script(void *arg)
{
    wait_ms(6000);   // 等开机稳定；开机停在主页，直接进上次的表盘
    int home = locked(app_perf_current);
    open_code(home);
    ESP_LOGI(TAG, "start, dial code %d, internal free %u (largest %u), psram free %u", home,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    atomic_store(&s_active, true);
    finger(CX, CX, false);
    wait_ms(200);

    phase("idle");
    wait_ms(3000);

    // 长按 1.2 秒回选择页
    phase(NULL);
    finger(CX, CX, true);
    wait_ms(1200);
    release();
    wait_ms(1000);

    // 选择页：按住左右来回拖（一直跟手，没有松手吸附），量稳态帧率；再在画面转 90°、30° 时各拖一次（推屏要逐点旋转）
    int deg0 = perf_disp_deg();
    static const int ROT[] = {-1, 90, 30};
    static const char *const RN[] = {"pick-drag", "rot90", "rot30"};
    for (int e = 0; e < 3; e++) {
        if (ROT[e] >= 0) {
            disp_set_rotation(ROT[e]);
            wait_ms(300);
        }
        phase(RN[e]);
        finger(CX, PY, true);
        drag(CX, PY, CX - 30, PY, 60);   // 先过 16 px 认方向
        int64_t t0 = esp_timer_get_time();
        while (esp_timer_get_time() - t0 < 3000000) {
            float t = (esp_timer_get_time() - t0) / 1e6f;
            finger(CX - 30 - (int)(150 * sinf(t * 2 * 3.14159f / 1.2f)), PY, true);   // 1.2 秒一个来回，±150 px
            wait_ms(5);
        }
        drag(atomic_load(&s_x), PY, CX, PY, 100);
        release();
        wait_ms(800);
    }
    disp_set_rotation(deg0);

    // 点中间进表盘（还是原来那个），然后在表盘上左右滑
    phase(NULL);
    tap(CX, PY);
    wait_ms(1500);
    phase("switch");
    for (int i = 0; i < 10; i++) {
        int dir = i % 2 ? 1 : -1;   // 左右交替，最后回到原表盘
        finger(CX - dir * 130, CX, true);
        drag(CX - dir * 130, CX, CX + dir * 130, CX, 100);
        release();
        wait_ms(700);
    }

    int map = find_map();
    if (map >= 0) {
        phase(NULL);
        open_code(map);
        wait_ms(1500);
        phase("map");
        wait_ms(6000);
    } else {
        ESP_LOGW(TAG, "没有地图表盘，跳过");
    }

    // 选择页一下一下翻页（快拖 170 px 松手：吸附动画 + 新邻居解码）。自行车一类只有几个，换到汽车「车速大字」那类翻
    int car = locked_find("white");
    if (car >= 0) {
        phase(NULL);
        open_code(car);
        wait_ms(1000);
        finger(CX, CX, true);   // 长按回选择页
        wait_ms(1200);
        release();
        wait_ms(1000);
        phase("pick-flip");
        for (int i = 0; i < 8; i++) {
            int dir = i < 4 ? -1 : 1;   // 先往后翻 4 个，再翻回来
            finger(CX, PY, true);
            drag(CX, PY, CX + dir * 170, PY, 180);
            release();
            wait_ms(600);
        }
    }

    phase(NULL);
    open_code(home);
    atomic_store(&s_active, false);
    s_name = NULL;
    ESP_LOGI(TAG, "done, back to dial code %d", home);
    vTaskDelete(NULL);
}

void perf_start(void)
{
    xTaskCreatePinnedToCore(stat_task, "perfstat", 3072, NULL, 2, NULL, 0);
    xTaskCreatePinnedToCore(script, "perf", 4096, NULL, 4, NULL, 0);
}
#endif
