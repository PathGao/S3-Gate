// 摩托 · 深色 GPS 车速大字。
// 海拔、卫星数、HDOP 来自手机 GPS（#SG），5 秒没更新显示「--」；航向来自 #p（pos_ok），没有显示「--」。
#include <math.h>
#include <time.h>
#include "uk.h"
#include "app.h"
#include "sys.h"

#define C_BG     0x020202
#define C_BAND   0x1B1E22
#define C_TITLE  0xFB8119
#define C_DATE   0x595460
#define C_SPEED  0xE2D0F5
#define C_UNIT   0xCEC3DC
#define C_VALUE  0xD6D6D9
#define C_LABEL  0x838189

// 日期行专用：Montserrat Bold 12 全 ASCII（main/fonts/font_gps_mb_12.c，只给本表盘用）
LV_FONT_DECLARE(font_gps_mb_12);
// 数据名（MAX SPD、ALT…）：Montserrat SemiBold 15（比思源黑体 Normal 粗、圆，和上面 Montserrat Bold 的数值同一家族）
LV_FONT_DECLARE(font_lbl_msb_15);

static lv_obj_t *s_date, *s_speed, *s_max, *s_hdg, *s_alt, *s_sats, *s_hdop;

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *font, uint32_t color,
                         int x, int y, const char *text)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(label, text);
    return label;
}

// 一个小字段：上面数值，下面灰色标签。(x, y) 是数值中心
static lv_obj_t *field(lv_obj_t *p, int x, int y, int label_y, const char *label)
{
    lv_obj_t *v = text_at(p, &font_mb_20, C_VALUE, x, y, "--");
    text_at(p, &font_lbl_msb_15, C_LABEL, x, label_y, label);
    return v;
}

// 缺对应字号时用等比缩放补字高，只允许 90%–110%（230–282）
static void scale_text(lv_obj_t *label, int scale)
{
    lv_obj_set_style_transform_pivot_x(label, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(label, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(label, LV_CLAMP(230, scale, 282), 0);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    // 底部灰带（没有下一页，不写「MORE」，只留灰带），屏幕圆自然裁掉两侧
    uk_box(p, UK_W, UK_W - 403, 0, C_BAND, 0, LV_ALIGN_TOP_LEFT, 0, 403);

    scale_text(text_at(p, &font_cnb_24, C_TITLE, 236, 56, "SPEED"), 243);
    s_date = text_at(p, &font_gps_mb_12, C_DATE, 233, 93, "--");

    s_speed = text_at(p, &font_bcm_137, C_SPEED, 234, 193, "--");
    text_at(p, &font_cnb_20, C_UNIT, 351, 233, "km/h");

    // 两行各自水平对齐，左右对称于屏幕中线
    s_max = field(p, 100, 299, 321, "MAX SPD");
    s_alt = field(p, 233, 299, 321, "ALT");
    s_hdg = field(p, 366, 299, 321, "HEADING");
    s_sats = field(p, 166, 352, 374, "SATS");
    s_hdop = field(p, 300, 352, 374, "HDOP");
}

static const char *compass(int deg)
{
    static const char *const d[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    return d[(((deg % 360) + 360) % 360 * 2 + 45) / 90 % 8];
}

static void update(const ride_state_t *s)
{
    static const char *const wd[] = {"Sunday", "Monday", "Tuesday", "Wednesday",
                                     "Thursday", "Friday", "Saturday"};
    struct tm now;
    if (sys_clock(&now)) {
        if (now.tm_year >= 120 && now.tm_mday >= 1)
            uk_text(s_date, "%04d-%02d-%02d %02d:%02d:%02d %s", now.tm_year + 1900, now.tm_mon + 1,
                    now.tm_mday, now.tm_hour, now.tm_min, now.tm_sec, wd[now.tm_wday % 7]);
        else
            uk_text(s_date, "-- %02d:%02d:%02d --", now.tm_hour, now.tm_min, now.tm_sec);
    } else {
        uk_text(s_date, "--");
    }

    bool ok = uk_speed_ok(s);
    uk_text(s_speed, ok ? "%d" : "--", uk_speed(s));

    // 最高速：骑行中每次车速仲裁都更新的 max_kmh（ble.c，开机起），没有再用导航结束的 #O 统计
    int mx = s->max_kmh > 0 ? (int)lroundf(s->max_kmh) : s->stat_ms ? s->stat_max_kmh : -1;
    uk_text(s_max, mx > 0 ? "%d" : "--", mx);

    if (s->pos_ok)
        uk_text(s_hdg, "%s(%d)", compass(s->pos_hdg), ((s->pos_hdg % 360) + 360) % 360);
    else
        uk_text(s_hdg, "--");

    bool gps = uk_gps_ok(s);
    if (gps && s->alt_ok) uk_text(s_alt, "%dm", (int)lroundf(s->alt_m));
    else uk_text(s_alt, "--");
    uk_text(s_sats, gps && s->gps_sats >= 0 ? "%d" : "--", s->gps_sats);
    if (gps && s->hdop >= 0) uk_text(s_hdop, "%.1f", s->hdop);
    else uk_text(s_hdop, "--");
}

const dial_t dial_moto_gps = {"gps", create, update, NULL, NULL, DIAL_MAIN};
