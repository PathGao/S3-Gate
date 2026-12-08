#include "panel.h"
#include "disp.h"
#include "sys.h"
#include "app.h"
#include "dials/uk.h"
#include "esp_app_desc.h"
#include "esp_timer.h"

#define WHITE 0xFFFFFF
#define MUTED 0xA9A9A9
#define BUTTON 0x292829
#define RED 0xFF5353
#define OFF_RED 0xB92530

typedef enum { CLOSED, QUICK, ABOUT } page_t;

static page_t s_page;
static lv_obj_t *s_root;
static lv_obj_t *s_clock, *s_battery, *s_sleep;
static lv_obj_t *s_ble, *s_voltage, *s_uptime;
static uint32_t s_last_input;

static const struct {
    int seconds;
    const char *label;
} sleep_modes[] = {
    {30, "自动熄屏 30 秒"},
    {60, "自动熄屏 1 分钟"},
    {120, "自动熄屏 2 分钟"},
    {300, "自动熄屏 5 分钟"},
    {0, "自动熄屏 从不"},
};

#define SLEEP_MODE_COUNT (sizeof sleep_modes / sizeof sleep_modes[0])

static void show_quick(void);
static void show_about(void);

static void on_input(lv_event_t *e)
{
    s_last_input = lv_tick_get();
    if (lv_event_get_code(e) == LV_EVENT_SHORT_CLICKED && s_page == QUICK &&
        lv_event_get_target_obj(e) == s_root) {
        panel_close();
    }
}

static void make_page(page_t page)
{
    panel_close();
    s_root = uk_box(lv_layer_top(), UK_W, UK_W, 0, 0, 0, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_root, on_input, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_root, on_input, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_root, on_input, LV_EVENT_SHORT_CLICKED, NULL);
    s_page = page;
    s_last_input = lv_tick_get();
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color,
                       int x, int y, const char *text)
{
    lv_obj_t *obj = uk_label(parent, font, color, LV_ALIGN_CENTER, x, y);
    lv_label_set_text(obj, text);
    return obj;
}

static lv_obj_t *button(int x, int y, int w, int h, uint32_t bg, uint32_t fg,
                        const lv_font_t *font, const char *text, lv_event_cb_t cb)
{
    lv_obj_t *obj = uk_box(s_root, w, h, LV_RADIUS_CIRCLE, bg, 0, LV_ALIGN_CENTER, x, y);
    lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_style_bg_color(obj, lv_color_hex(bg == OFF_RED ? 0x8C1D26 : 0x404040), LV_STATE_PRESSED);
    lv_obj_add_event_cb(obj, cb, LV_EVENT_CLICKED, NULL);
    return label(obj, font, fg, 0, 0, text);
}

static void on_sleep(lv_event_t *e)
{
    (void)e;
    int seconds = sys_sleep_s();
    size_t i = 0;
    while (i < SLEEP_MODE_COUNT && sleep_modes[i].seconds != seconds) i++;
    i = i < SLEEP_MODE_COUNT ? (i + 1) % SLEEP_MODE_COUNT : 0;
    sys_set_sleep_s(sleep_modes[i].seconds);
    uk_text(s_sleep, "%s", sleep_modes[i].label);
}

static void on_screen_off(lv_event_t *e)
{
    (void)e;
    disp_set_power(false);
    panel_close();
}

static void on_poweroff(lv_event_t *e) { (void)e; sys_poweroff(); }
static void on_about(lv_event_t *e) { (void)e; show_about(); }
static void on_back(lv_event_t *e) { (void)e; show_quick(); }
static void on_home(lv_event_t *e) { (void)e; app_request_home(); panel_close(); }

static void on_arc(lv_event_t *e)
{
    lv_obj_t *arc = lv_event_get_target_obj(e);
    lv_obj_t *value = lv_event_get_user_data(e);
    bool volume = lv_arc_get_mode(arc) == LV_ARC_MODE_REVERSE;
    int pct = lv_arc_get_value(arc);

    switch (lv_event_get_code(e)) {
    case LV_EVENT_VALUE_CHANGED:
        uk_text(value, "%d%%", pct);
        if (!volume) sys_set_brightness(pct);
        break;
    case LV_EVENT_RELEASED:
        if (volume && pct != sys_volume()) sys_set_volume(pct);
        break;
    case LV_EVENT_PRESS_LOST:
        if (volume) {
            lv_arc_set_value(arc, sys_volume());
            uk_text(value, "%d%%", lv_arc_get_value(arc));
        }
        break;
    default:
        break;
    }
}

static void make_arc(bool volume)
{
    const int x = volume ? 142 : -142;
    const uint32_t accent = volume ? UK_CAR : UK_MOTO;
    lv_obj_t *arc = lv_arc_create(s_root);
    lv_obj_remove_style_all(arc);
    lv_obj_set_size(arc, 454, 454);
    lv_obj_center(arc);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(arc, LV_OBJ_FLAG_ADV_HITTEST | LV_OBJ_FLAG_PRESS_LOCK | LV_OBJ_FLAG_EVENT_BUBBLE);
    // 圆内可触带从半径约 165 延伸到 233，包含轨道内侧的黑边。
    lv_obj_set_ext_click_area(arc, 32);
    lv_arc_set_bg_angles(arc, 130, 230);
    if (volume) {
        lv_arc_set_rotation(arc, 180);
        lv_arc_set_mode(arc, LV_ARC_MODE_REVERSE);
    }
    lv_arc_set_range(arc, volume ? 0 : 5, 100);
    lv_arc_set_value(arc, volume ? sys_volume() : sys_brightness());
    lv_obj_set_style_arc_width(arc, 31, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 31, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, lv_color_hex(UK_DIM), LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_color_hex(accent), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);

    label(s_root, &font_cnb_24, MUTED, x, -23, volume ? "音量" : "亮度");
    lv_obj_t *value = label(s_root, &font_cnb_32, WHITE, x, 12, "");
    uk_text(value, "%d%%", lv_arc_get_value(arc));
    lv_obj_add_event_cb(arc, on_arc, LV_EVENT_VALUE_CHANGED, value);
    lv_obj_add_event_cb(arc, on_arc, LV_EVENT_RELEASED, value);
    lv_obj_add_event_cb(arc, on_arc, LV_EVENT_PRESS_LOST, value);
}

static void update_quick(const ride_state_t *s)
{
    struct tm now;
    if (sys_clock(&now)) uk_text(s_clock, "%02d:%02d", now.tm_hour, now.tm_min);
    else uk_text(s_clock, "--:--");

    const char *status = s->sys_charged ? "  已充满" : s->sys_charging ? "  充电中" : "";
    if (!s->sys_batt) uk_text(s_battery, "--%%");
    else if (s->sys_batt_pct < 15) uk_text(s_battery, "#FF5353 %d%%#%s", s->sys_batt_pct, status);
    else uk_text(s_battery, "%d%%%s", s->sys_batt_pct, status);
}

static void show_quick(void)
{
    make_page(QUICK);
    make_arc(false);
    make_arc(true);
    s_clock = label(s_root, &font_rcb_64, WHITE, 0, -146, "");
    s_battery = label(s_root, &font_cnb_24, WHITE, 0, -89, "");
    lv_label_set_recolor(s_battery, true);
    button(-49, -1, 84, 84, BUTTON, WHITE, &font_cnb_24, "熄屏", on_screen_off);
    button(49, -1, 84, 84, BUTTON, RED, &font_cnb_24, "关机", on_poweroff);
    s_sleep = button(0, 97, 232, 64, BUTTON, WHITE, &font_cnb_24, "", on_sleep);
    button(-54, 169, 100, 64, BUTTON, WHITE, &font_cnb_24, "换车型", on_home);
    button(54, 169, 100, 64, 0, WHITE, &font_cnb_24, "关于", on_about);

    int seconds = sys_sleep_s();
    for (size_t i = 0; i < SLEEP_MODE_COUNT; i++) {
        if (sleep_modes[i].seconds == seconds) {
            uk_text(s_sleep, "%s", sleep_modes[i].label);
            break;
        }
    }
    if (!lv_label_get_text(s_sleep)[0]) uk_text(s_sleep, "自动熄屏 %d 秒", seconds);
    ride_state_t state;
    ride_state_get(&state);
    update_quick(&state);
}

static void update_about(const ride_state_t *s)
{
    uk_text(s_ble, "蓝牙名  %s", s->ble_name[0] ? s->ble_name : "--");
    if (s->sys_batt) uk_text(s_voltage, "电池电压  %.2f V", (double)s->sys_batt_v);
    else uk_text(s_voltage, "电池电压  --");
    unsigned long seconds = (unsigned long)(esp_timer_get_time() / 1000000);
    uk_text(s_uptime, "开机时长  %lu:%02lu:%02lu", seconds / 3600, seconds / 60 % 60, seconds % 60);
}

static void show_about(void)
{
    make_page(ABOUT);
    label(s_root, &font_cnb_32, WHITE, 0, -151, "关于");
    label(s_root, &font_cn_24, WHITE, 0, -105, "ESP32-S3-Touch-AMOLED-1.75C");
    label(s_root, &font_cnb_24, MUTED, 0, -60, "固件版本");
    lv_obj_t *version = label(s_root, &font_mb_20, WHITE, 0, -21, esp_app_get_description()->version);
    lv_obj_set_width(version, 344);
    s_ble = label(s_root, &font_cn_24, WHITE, 0, 26, "");
    s_voltage = label(s_root, &font_cn_24, WHITE, 0, 63, "");
    s_uptime = label(s_root, &font_cn_24, WHITE, 0, 100, "");
    button(0, 169, 112, 64, 0, WHITE, &font_cnb_24, "返回", on_back);

    ride_state_t state;
    ride_state_get(&state);
    update_about(&state);
}

void panel_open(void)
{
    if (s_page != QUICK) show_quick();
}

void panel_close(void)
{
    if (s_root) lv_obj_delete(s_root);
    s_root = NULL;
    s_page = CLOSED;
}

bool panel_is_open(void)
{
    return s_page != CLOSED;
}

void panel_tick(const ride_state_t *s)
{
    uint32_t idle = lv_tick_elaps(s_last_input);
    switch (s_page) {
    case QUICK:
        if (idle >= 8000) panel_close();
        else update_quick(s);
        break;
    case ABOUT:
        update_about(s);
        break;
    case CLOSED:
        break;
    }
}
