// 屏上提示：lv_layer_top 上一个小标签（同 app.c 的 s_low_batt 做法），不接触摸、不挡手势。
// 「● 录音 N 秒」「已标记 #N」「更新中」。OTA 下载、待切换都不提示（用户只管骑车，2026-12-08）。
// 别的任务只改下面几个原子量，标签在 LVGL 任务的定时器里改（那里已经拿着 disp_lock）。
// 顺带：在触摸输入设备上挂一个回调记最近碰屏的时间（安静时刻用）；定时器每跑一次记一下时间，新固件自检用它判断 LVGL 还活着。
// 标签比 app_init 建的东西先建，在 lv_layer_top 里垫底：快捷面板打开时盖住它。
#include <stdatomic.h>
#include <string.h>
#include "disp.h"
#include "dl_priv.h"
#include "lvgl.h"

LV_FONT_DECLARE(font_dl_24);   // components/devlink/font_dl_24.c，gen_font.sh 生成

#define TICK_MS 200
#define MARK_SHOW_MS 2000

static lv_obj_t *s_lbl;
static atomic_llong s_last_ms, s_touch_ms, s_mark_until;
static atomic_int s_rec = -1;
static atomic_uint s_mark_id;
static atomic_bool s_updating;

int64_t dl_ui_alive_ms(void) { return atomic_load(&s_last_ms); }
int64_t dl_ui_touch_ms(void) { return atomic_load(&s_touch_ms); }
void dl_ui_rec(int secs) { atomic_store(&s_rec, secs); }
void dl_ui_updating(void) { atomic_store(&s_updating, true); }

void dl_ui_mark(uint32_t id)
{
    atomic_store(&s_mark_id, id);
    atomic_store(&s_mark_until, dl_now_ms() + MARK_SHOW_MS);
}

static void on_touch(lv_event_t *e)
{
    (void)e;
    atomic_store(&s_touch_ms, dl_now_ms());
}

static void tick(lv_timer_t *t)
{
    (void)t;
    int64_t now = dl_now_ms();
    atomic_store(&s_last_ms, now);
    char b[40];
    int rec = atomic_load(&s_rec);
    if (atomic_load(&s_updating)) lv_snprintf(b, sizeof b, "更新中");
    else if (rec >= 0) lv_snprintf(b, sizeof b, "● 录音 %d 秒", rec);
    else if (now < atomic_load(&s_mark_until)) lv_snprintf(b, sizeof b, "已标记 #%u", (unsigned)atomic_load(&s_mark_id));
    else b[0] = 0;
    if (!b[0]) {
        lv_obj_add_flag(s_lbl, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (strcmp(lv_label_get_text(s_lbl), b) != 0) lv_label_set_text(s_lbl, b);
    lv_obj_remove_flag(s_lbl, LV_OBJ_FLAG_HIDDEN);
}

void dl_ui_init(void)
{
    disp_lock(-1);
    s_lbl = lv_label_create(lv_layer_top());
    lv_obj_set_style_text_font(s_lbl, &font_dl_24, 0);
    lv_obj_set_style_text_color(s_lbl, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_color(s_lbl, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_lbl, LV_OPA_70, 0);
    lv_obj_set_style_pad_hor(s_lbl, 12, 0);
    lv_obj_set_style_pad_ver(s_lbl, 4, 0);
    lv_obj_set_style_radius(s_lbl, 16, 0);
    lv_label_set_text(s_lbl, "");
    lv_obj_align(s_lbl, LV_ALIGN_TOP_MID, 0, 70);   // 电量低提示在 32，错开
    lv_obj_remove_flag(s_lbl, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_lbl, LV_OBJ_FLAG_HIDDEN);
    // 触摸输入设备上加一个回调（app.c 自己的回调照旧），只记时间
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in)) {
        if (lv_indev_get_type(in) != LV_INDEV_TYPE_POINTER) continue;
        lv_indev_add_event_cb(in, on_touch, LV_EVENT_PRESSED, NULL);
        lv_indev_add_event_cb(in, on_touch, LV_EVENT_PRESSING, NULL);
        lv_indev_add_event_cb(in, on_touch, LV_EVENT_RELEASED, NULL);
    }
    lv_timer_create(tick, TICK_MS, NULL);
    disp_unlock();
}
