#include "disp.h"
#include "esp_app_desc.h"
#include "esp_timer.h"
#include "ride_state.h"
#include "sys.h"
#include "lvgl.h"

ride_state_t preview_ride;
bool preview_screen_on = true;
bool preview_powered_off;
bool preview_clock_set = true;
int preview_volume_writes;

static int s_brightness = 80;
static int s_volume = 60;
static int s_sleep_s = 120;

void ride_state_get(ride_state_t *out) { *out = preview_ride; }
void disp_set_power(bool on) { preview_screen_on = on; }
void sys_poweroff(void) { preview_powered_off = true; }
int sys_brightness(void) { return s_brightness; }
void sys_set_brightness(int pct) { s_brightness = pct; }
int sys_volume(void) { return s_volume; }
void sys_set_volume(int pct) { s_volume = pct; preview_volume_writes++; }
int sys_sleep_s(void) { return s_sleep_s; }
void sys_set_sleep_s(int s) { s_sleep_s = s; }

// 预览的「现在」：2026-12-07 星期一 12:34:00。时分秒不要改，几十个表盘的对比图依赖 12:34。
// 场景可以覆盖时分秒（preview.c 的 scene_t.clock），每个场景开始前 preview.c 会先恢复成这个默认值。
const struct tm preview_now_default = {.tm_year = 2026 - 1900, .tm_mon = 12 - 1, .tm_mday = 7, .tm_wday = 1,
                                       .tm_yday = 340, .tm_hour = 12, .tm_min = 34, .tm_sec = 0};
struct tm preview_now = {.tm_year = 2026 - 1900, .tm_mon = 12 - 1, .tm_mday = 7, .tm_wday = 1,
                         .tm_yday = 340, .tm_hour = 12, .tm_min = 34, .tm_sec = 0};

bool sys_clock(struct tm *out)
{
    *out = preview_now;
    return preview_clock_set;
}

const esp_app_desc_t *esp_app_get_description(void)
{
    static const esp_app_desc_t desc = {.version = "0.1.0-preview"};
    return &desc;
}

int64_t esp_timer_get_time(void)
{
    return (3723 * INT64_C(1000) + lv_tick_get()) * 1000;
}

// 表盘列表（main/dial_pref.c 要 NVS，主机上不编）：主机预览没有用户列表，一律用默认列表（正式表盘，Beta 不放）
#include "dial_pref.h"
#include "dial_list.h"
int dial_pref_get(int mode, unsigned char *out, bool *custom)
{
    if (custom) *custom = false;
    return dlist_default(mode, out);
}
void dial_pref_init(void) {}
void dial_pref_set(int mode, const unsigned char *l, int n) { (void)mode; (void)l; (void)n; }
unsigned dial_pref_gen(void) { return 0; }
