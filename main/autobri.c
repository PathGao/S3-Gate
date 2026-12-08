// 自动亮度（G2），说明见 autobri.h
#include "autobri.h"
#include "disp.h"
#include "s3ext.h"
#include "s3link.h"
#include "sys.h"
#include "esp_log.h"
#include <time.h>

static int s_night = -1;          // 最近一次 tick 算出的日夜，-1 还没 tick
static bool s_phone_on;
static int s_phone_bri;
static int s_applied = -1;

int autobri_shown(int day)
{
    if (s_night < 0) return day;
    return autobri_pick(day, (int)s3link_cfg(S3K_BRN), s_night, s_phone_on, s_phone_bri);
}

void autobri_tick(const ride_state_t *s)
{
    struct tm t;
    bool ok = sys_clock(&t);
    int night = autobri_night(s3ext_night(s->night_cfg, s->night_known, s->night_phone), ok, ok ? t.tm_hour : 0);
    s_phone_on = s->phone_connected;
    s_phone_bri = s->phone_bri;
    s_night = night;
    int v = autobri_shown(sys_brightness());
    if (v == s_applied) return;
    ESP_LOGI("bri", "亮度 %d%%（%s，手动 %d%%，夜间档 %ld%%%s）", v, night ? "夜间" : "白天", sys_brightness(),
             (long)s3link_cfg(S3K_BRN), s_phone_on && s_phone_bri ? "，听手机 #b" : "");
    s_applied = v;
    disp_set_brightness(v);
}
