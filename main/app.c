#include "app.h"
#include "dial_codes.h"
#include "dial_list.h"
#include "dial_pref.h"
#include "mode.h"
#include "uk.h"
#include "ble.h"
#include "disp.h"
#include "panel.h"
#include "sys.h"
#include "s3link.h"
#include "s3ext.h"
#include "esp_timer.h"
#include "devlink.h"
#include "sdkconfig.h"
#include <stdlib.h>
#include <string.h>
#include "climb_view.h"
#include "gesture.h"
#include "menu.h"
#include "autopage.h"
#include "uk_map.h"
#include "thumb.h"
#include "autobri.h"
#include "fx.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_system.h"

static const char *TAG = "app";

// 当前 app（下标同 ride_mode_t）和表盘
static int s_app, s_dial;
static int s_home;               // 当前 app 上一个主表盘（不是侧页），侧页自动返回用
static lv_obj_t *s_box;          // 当前表盘的容器，换表盘时整个删掉
static lv_obj_t *s_pop;          // 弹出层（来电、配对），在表盘之上、手势层之下
static const dial_t *s_cur;
static uint32_t s_seq;
static bool s_stale, s_force, s_popped;
static int64_t s_side_ms;        // 进入侧页的时间
static lv_indev_t *s_pointer;
static int64_t s_activity_ms;
static lv_obj_t *s_low_batt;
static lv_obj_t *s_stale_ui;     // 框架统一的「数据中断」红圈，盖在没有自己提示的表盘上
static bool s_stale_shown;
static int s_prev_batt = -1;
static int64_t s_low_batt_until;
static int s_told_mode = -1, s_told_dial = -1;   // 最近回报给手机的模式、表盘（G,M / G,D）

// 现在在哪一层（docs/operation-logic.md 第 0 节）：表盘 → 长按 → 选择页 → 长按 → 主页。
// 菜单开着时表盘已经删掉（s_cur = NULL），回表盘时重建
enum { LAYER_DIAL, LAYER_PICK, LAYER_HOME };
static int s_layer = LAYER_DIAL;
static int64_t s_menu_ms;        // 菜单里最近一次操作；10 秒没碰回原来的表盘，什么都不改
static bool s_req_home;          // 快捷面板请求回主页（app_request_home）
static int s_req_pick = -2;      // 表盘请求开选择页（app_request_picker），-2 = 没有
#define MENU_IDLE_MS 10000
// 开机（docs/operation-logic.md 2.1）：主页倒数 3 秒，不碰就进上次的表盘；第一次开机（NVS 没存过模式）停在主页等选
#define BOOT_MS 3000
static int64_t s_boot_ms;        // 主页倒数开始的时间，0 = 不在倒数
static bool s_first;             // 第一次开机、还没选过模式：菜单不超时，选择页超时或长按回主页

// 爬坡自动切页（docs/free-climb.md 4.9）：坡起点切到 bike_climb，登顶 10 秒后或爬坡结束切回原表盘；
// 让开菜单和刚碰过的屏幕，手动操作过这段坡就不再切（autopage.c，docs/operation-logic.md 第 7 节）
static autopage_climb_t s_climb = {.ret = -1};

// 触摸：按下时间和位置，来电页按住接听，长按回上一层（docs/operation-logic.md 第 4 节）
static bool s_down;
static int64_t s_down_ms, s_answer_ms;
static int64_t s_touch_ms;       // 最近一次按下或松开，自动切页让开刚碰过屏的 3 秒（P3）
static lv_point_t s_p0, s_p1;
static lv_obj_t *s_ring;         // 长按进度环，跟着手指

#define HOLD_MS 200              // 来电页按住 0.2 秒接听
#define ANSWER_RETRY_MS 4000     // 4 秒还在响，允许再按一次
#define RING_R 70

static void show(void);
static int load_dial(int app);
static int wrap(int v, int n);

static bool popup_on(void) { return s_popped; }

static void go_up(void);
static void open_home(void);
static void open_pick(int mode, int dial);
static int pick_start(int mode);

static bool still(void) { return gest_still(s_p1.x - s_p0.x, s_p1.y - s_p0.y); }

// 长按：按住不动 0.8 秒回上一层。0.3 秒起在手指周围画进度环，中途松手或挪开什么都不发生。
// 弹出层（来电按住接听、配对）、快捷面板开着、熄屏时不算
static void long_press_tick(void)
{
    bool live = s_down && still() && !popup_on() && !panel_is_open() && disp_is_on() &&
                !(s_layer == LAYER_PICK && menu_pick_dragging());   // 选择页已经在拖：不算长按
    int k = gest_long(live ? esp_timer_get_time() / 1000 - s_down_ms : 0);
    if (k < 0) {
        uk_show(s_ring, false);
        return;
    }
    if (k >= 1000) {
        uk_show(s_ring, false);
        s_down = false;   // 松手时不再算点按、滑动
        if (s_pointer) lv_indev_wait_release(s_pointer);
        go_up();
        return;
    }
    lv_obj_set_pos(s_ring, s_p0.x - RING_R, s_p0.y - RING_R);
    uk_arc_set(s_ring, k);
    uk_show(s_ring, true);
}

static void on_pointer(lv_event_t *e)
{
    s_activity_ms = esp_timer_get_time() / 1000;
    if (lv_event_get_code(e) == LV_EVENT_PRESSED && !disp_is_on()) {
        lv_indev_t *in = lv_event_get_current_target(e);
        s_down = false;
        lv_indev_stop_processing(in);
        lv_indev_wait_release(in);
        disp_set_power(true);
    }
}

static void screen_tick(const ride_state_t *s)
{
    int key = sys_key_take();
    bool on = disp_is_on();
    bool touch = s_pointer && lv_indev_get_state(s_pointer) == LV_INDEV_STATE_PRESSED;
    bool moving = s->speed_src != SPD_NONE && s->speed_kmh > 3;
    bool junction = s->phone_connected && s->nav_active && s->nav_dir != 'A' && s->nav_dist_m < 500;
#if CONFIG_S3GATE_DEMO
    // 演示数据的假车速、假导航不算活动，否则开发时屏幕永远不熄。
    moving = junction = false;
#endif
    if (touch || key != SYS_KEY_NONE || moving || popup_on() || junction) {
        s_activity_ms = uk_now_ms;
        if (!on) disp_set_power(true);
        disp_set_dim(false);
    } else {
        // 熄屏分两段（S4）：到点前先暗到 20%，暗的这段有动作就恢复亮度；到点熄屏。
        // 暗屏时长取设定的一半、最多 10 秒（30 秒设定 = 亮 20 秒 + 暗 10 秒）
        int sleep = sys_sleep_s();
        int64_t idle = uk_now_ms - s_activity_ms, total = (int64_t)sleep * 1000;
        int64_t dim = total / 2 < 10000 ? total / 2 : 10000;
        if (on && sleep > 0 && idle >= total) disp_set_power(false);
        else disp_set_dim(on && sleep > 0 && idle >= total - dim);
    }
    if (on && key != SYS_KEY_NONE) {
        s_down = false;
        // 电源键：长按开关快捷面板；短按先收起面板，没有面板就回上一层（表盘 → 选择页 → 主页）
        if (key == SYS_KEY_LONG) {
            if (panel_is_open()) panel_close();
            else panel_open();
        } else if (panel_is_open()) {
            panel_close();
        } else if (!popup_on()) {
            uk_show(s_ring, false);
            go_up();
        }
    }
    panel_tick(s);
    if (s_req_home && !panel_is_open()) {
        s_req_home = false;
        autopage_climb_manual(&s_climb);
        open_home();
    }
}

static void battery_tick(const ride_state_t *s)
{
    int pct = s->sys_batt_pct;
    if (s->sys_batt && !s->sys_usb &&
        ((s_prev_batt >= 15 && pct < 15) || (s_prev_batt >= 5 && pct < 5))) {
        lv_label_set_text_fmt(s_low_batt, "电量低 %d%%", pct);
        lv_obj_move_foreground(s_low_batt);
        lv_obj_remove_flag(s_low_batt, LV_OBJ_FLAG_HIDDEN);
        s_low_batt_until = uk_now_ms + 4000;
    }
    s_prev_batt = s->sys_batt ? pct : -1;
    if (s->sys_usb || uk_now_ms >= s_low_batt_until)
        lv_obj_add_flag(s_low_batt, LV_OBJ_FLAG_HIDDEN);
}

// 导航中离路口不到 200 米（直行不算）
static bool near_turn(const ride_state_t *s)
{
    return s->phone_connected && s->nav_active && s->nav_dir != 'S' && s->nav_dist_m > 0 && s->nav_dist_m < 200;
}

// 侧页自动回主表盘：
// 天气页导航中看 15 秒或快到路口就回；音乐页快到路口且已看了 3 秒才回，平时留着方便连续切歌
// 菜单开着、刚碰过屏不拽（P5）
static bool side_should_return(const ride_state_t *s, bool may)
{
    if (!s_cur) return false;
    return autopage_side_return(s_cur->side, s->phone_connected && s->nav_active, near_turn(s), uk_now_ms - s_side_ms,
                                may);
}

static void clear_req_fn(ride_state_t *s, void *ctx)
{
    s->req_mode = -1;
    s->req_dial_mode = s->req_dial = -1;
    s->req_pal_mode = s->req_pal_dial = s->req_pal = -1;
}

static bool has_pal(const dial_t *d) { return d->pal && d->pal_n >= 2; }

// 选择页里点过配色、还没存的表盘（选择页那个模式的注册下标，一位一个）
#define PAL_DIRTY_N 128
static uint8_t s_pal_dirty[PAL_DIRTY_N / 8];

static void pal_flush(void)
{
    int m = menu_pick_mode();
    for (int d = 0; d < g_apps[m].dial_count && d < PAL_DIRTY_N; d++) {
        if (!(s_pal_dirty[d / 8] & (1u << (d % 8)))) continue;
        const dial_t *t = g_apps[m].dials[d];
        if (has_pal(t)) {
            mode_pal_save((ride_mode_t)m, d, *t->pal);
            s3link_report_pal(m, d, *t->pal);
        }
    }
    memset(s_pal_dirty, 0, sizeof s_pal_dirty);
}

// 开机：把 NVS 里各表盘的配色写回表盘的配色变量（在任何 create 之前）
static void load_pals(void)
{
    for (int a = 0; a < g_app_count; a++)
        for (int d = 0; d < g_apps[a].dial_count; d++) {
            const dial_t *t = g_apps[a].dials[d];
            if (!has_pal(t)) continue;
            int p = mode_pal_load((ride_mode_t)a, d);
            if (p >= 0 && p < t->pal_n) *t->pal = p;
        }
}

// 手机 #SP：合法就写配色、存 NVS，是当前表盘就重建；不管合不合法都回报 G,P（App 以回报为准，没有配色的表盘回 0）
static void apply_pal(int m, int d, int p)
{
    if (m < 0 || m >= g_app_count || d < 0 || d >= g_apps[m].dial_count) return;
    const dial_t *t = g_apps[m].dials[d];
    if (!has_pal(t)) {
        s3link_report_pal(m, d, 0);
        return;
    }
    if (p < t->pal_n && p != *t->pal) {
        *t->pal = p;
        mode_pal_save((ride_mode_t)m, d, p);
        if (s_layer == LAYER_DIAL && m == s_app && d == s_dial) show();
        if (s_layer == LAYER_PICK) menu_pick_refresh();
    }
    s3link_report_pal(m, d, *t->pal);
}

// 表盘列表（docs/operation-logic.md 3.6）：dial 在不在模式 m 生效的列表里。编号表和注册表对不上（tools/try_dial.sh）时不管列表
static bool in_list(int m, int d)
{
    unsigned char l[DLIST_MAX];
    int n = dial_pref_get(m, l, NULL);
    return n == 0 || dial_main_count(m) == 0 || dlist_has(l, n, d);
}

// 模式 m 存的表盘不在列表里（被取消、或是没勾的 Beta）：换成列表里第一个主表盘，存 NVS。返回能用的表盘
static int list_keep(int m, int d)
{
    unsigned char l[DLIST_MAX];
    int n = dial_pref_get(m, l, NULL);
    int k = dlist_keep(m, l, n, d);
    if (k < 0 || k >= g_apps[m].dial_count || g_apps[m].dials[k]->side != DIAL_MAIN) return d;
    if (k != d) {
        ESP_LOGI(TAG, "表盘列表：%s 模式第 %d 个不在列表里，换成第 %d 个", mode_name((ride_mode_t)m), d, k);
        mode_dial_save((ride_mode_t)m, k);
    }
    return k;
}

// 手机 #SL 改了列表（dial_pref_gen 变了）：各模式存的表盘不在列表里就换成第一个、回报 G,D；
// 当前模式在表盘上就重建（在侧页上且侧页被取消也回主表盘），选择页开着就按新列表重建
static unsigned s_dl_gen;
static void list_tick(void)
{
    unsigned g = dial_pref_gen();
    if (g == s_dl_gen) return;
    s_dl_gen = g;
    for (int a = 0; a < g_app_count; a++) {
        if (a == s_app) continue;
        int d = wrap(mode_dial_load((ride_mode_t)a), g_apps[a].dial_count);
        int k = list_keep(a, g_apps[a].dials[d]->side == DIAL_MAIN ? d : 0);
        if (k != d) s3link_report_dial(a, k);
    }
    int k = list_keep(s_app, s_home);
    bool side_gone = s_dial != s_home && !in_list(s_app, s_dial);
    bool moved = k != s_home;
    s_home = k;
    if (moved || side_gone) s_dial = k;
    if (s_layer == LAYER_DIAL && (moved || side_gone)) show();
    else if (s_layer == LAYER_PICK) open_pick(menu_pick_mode(), pick_start(menu_pick_mode()));
}

// 手机 #SM / #SD：在界面任务里应用，存 NVS，回报 G,M / G,D（同一个值也回报，App 以回报为准）
static void apply_requests(const ride_state_t *s)
{
    if (s->req_mode < 0 && s->req_dial < 0 && s->req_pal < 0) return;
    ride_state_update(clear_req_fn, NULL);
    if (s->req_pal >= 0) apply_pal(s->req_pal_mode, s->req_pal_dial, s->req_pal);
    if (s->req_mode >= 0 && s->req_mode < g_app_count) {
        if (s->req_mode != s_app) {
            ESP_LOGI(TAG, "手机 #SM 切模式：%s → %s", mode_name((ride_mode_t)s_app), mode_name((ride_mode_t)s->req_mode));
            s_app = s->req_mode;
            s_dial = load_dial(s_app);
            mode_save((ride_mode_t)s_app);
            autopage_climb_manual(&s_climb);
            show();   // show 里回报 G,M、G,D
        } else {
            s3link_report_mode(s_app);
            s3link_report_dial(s_app, s_dial);
        }
    }
    int m = s->req_dial_mode, d = s->req_dial;
    if (d >= 0 && m >= 0 && m < g_app_count) {
        bool ok = d < g_apps[m].dial_count && g_apps[m].dials[d]->side == DIAL_MAIN && in_list(m, d);
        if (ok) {
            mode_dial_save((ride_mode_t)m, d);
            if (m == s_app && d != s_dial) {
                s_dial = d;
                autopage_climb_manual(&s_climb);
                show();   // show 里回报 G,D
                return;
            }
        }
        s3link_report_dial(m, m == s_app ? s_dial : load_dial(m));
    }
    // 手机上明确操作过模式、表盘：菜单开着（含开机倒数）也关掉，按手机的来（P4）
    if (s_layer != LAYER_DIAL && (s->req_mode >= 0 || s->req_dial >= 0)) {
        if (s_first) mode_save((ride_mode_t)s_app);   // 第一次开机由手机定了模式，也算选过
        s_first = false;
        show();
    }
}

// 日夜（C13）：nig 设置和手机 #n 合成，变的那一刻把有日夜两套配色的表盘切过去（app.h night_skin_pal）。
// 只在变的时候改，之后人手动点换回去不跟它抢；开机第一次算出来也算一次变
static int s_night = -1;
static void night_tick(const ride_state_t *s)
{
    int n = s3ext_night(s->night_cfg, s->night_known, s->night_phone);
    if (n < 0 || n == s_night) return;
    s_night = n;
    bool cur = false;
    for (int a = 0; a < g_app_count; a++)
        for (int d = 0; d < g_apps[a].dial_count; d++) {
            const dial_t *t = g_apps[a].dials[d];
            int p = night_skin_pal(t, n);
            if (p < 0 || p == *t->pal) continue;
            *t->pal = p;
            mode_pal_save((ride_mode_t)a, d, p);
            s3link_report_pal(a, d, p);
            if (a == s_app && d == s_dial) cur = true;
        }
    if (cur && s_layer == LAYER_DIAL) show();
    if (s_layer == LAYER_PICK) menu_pick_refresh();
}

// 新通知出现时响一声（标志位 0 静音时不响）；配对、来电盖着时不响，它也不会显示
static uint8_t s_beep_id;
static int64_t s_beep_ms = -1;
static void note_beep(const ride_state_t *s)
{
    if (s->pair_state || popup_call_active(s) || !popup_note_active(s)) return;
    if (s->note_id == s_beep_id && s->note_ms == s_beep_ms) return;
    s_beep_id = s->note_id;
    s_beep_ms = s->note_ms;
    if (!(s->note_flags & S3_NOTE_MUTE)) sys_beep();
}

static int climb_dial(void)
{
    if (RIDE_MODE_BIKE >= g_app_count) return -1;
    const app_t *a = &g_apps[RIDE_MODE_BIKE];
    for (int i = 0; i < a->dial_count; i++)
        if (strcmp(a->dials[i]->name, "climb") == 0) return i;
    return -1;
}

// 每拍都跑（菜单开着也跑，才不会漏掉坡起点）；菜单开着时「当前表盘」是进菜单前那个
static void climb_switch(const ride_state_t *s, bool may)
{
    uint8_t st = climb_view_live(s, uk_now_ms) ? s->climb_state : 0;
    bool main = s_cur ? s_cur->side == DIAL_MAIN : true;
    int to;
    int a = autopage_climb_step(&s_climb, st, uk_now_ms, s_app == RIDE_MODE_BIKE, s_dial, climb_dial(), main, may, &to);
    if (a != AUTOPAGE_NONE && s_layer == LAYER_DIAL) {
        s_dial = to;
        show();
    }
}

// 内存日志：每 10 秒一行 PSRAM 和内部 RAM 的剩余、历史最小、最大连续块，和地图、缩略图各占多少（docs/operation-logic.md「内存预算」）
static void mem_log(void)
{
    static int64_t at;
    if (uk_now_ms - at < 10000) return;
    at = uk_now_ms;
    size_t r, fc, fo, rt;
    ride_map_bytes(&r, &fc, &fo, &rt);
    ESP_LOGI("mem", "PSRAM 剩 %u 最小 %u 最大块 %u；内部 剩 %u 最小 %u 最大块 %u；四色 %u 全彩 %u 上一帧 %u 路线 %u 文字图 %u 缩略图 %u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), (unsigned)r, (unsigned)fc, (unsigned)fo, (unsigned)rt,
             (unsigned)ride_img_bytes(), (unsigned)thumb_bytes());
}

static void tick(lv_timer_t *t)
{
    static ride_state_t s;   // 1 KB 多，不放 LVGL 任务栈上
    ride_state_get(&s);
    uk_now_ms = esp_timer_get_time() / 1000;
    mem_log();
    apply_requests(&s);
    list_tick();
    night_tick(&s);
    bool may = autopage_may(s_layer != LAYER_DIAL, popup_on(), uk_now_ms, s_touch_ms);
    climb_switch(&s, may);
    if (s_layer == LAYER_DIAL) {
        if (side_should_return(&s, may)) {
            s_dial = s_home;
            show();
        }
    } else if (s_boot_ms) {
        int64_t el = uk_now_ms - s_boot_ms;   // 开机倒数：环走一圈，名字后面 3、2、1
        if (el >= BOOT_MS) show();
        else menu_home_countdown((int)(el * 1000 / BOOT_MS), (int)((BOOT_MS - el + 999) / 1000));
    } else if (uk_now_ms - s_menu_ms >= MENU_IDLE_MS) {
        // 菜单 10 秒没碰：回进菜单之前的表盘，模式、表盘都不变。第一次开机没得回，选择页退回主页等着
        if (!s_first) show();
        else if (s_layer == LAYER_PICK) open_home();
    }

    // 来电页按住不动 0.2 秒：请求接听
    bool call = popup_call_active(&s);
    float hold = 0;
    if (s_answer_ms && uk_now_ms - s_answer_ms > ANSWER_RETRY_MS) s_answer_ms = 0;
    if (call && !s.pair_state && !panel_is_open() && disp_is_on() && s_down && still() && !s_answer_ms) {
        hold = (uk_now_ms - s_down_ms) / (float)HOLD_MS;
        if (hold >= 1) {
            ble_phone_send("T,A");
            s_answer_ms = uk_now_ms;
            hold = 0;
        }
    }
    if (!call) s_answer_ms = 0;
    note_beep(&s);
    s_popped = popup_update(s_pop, &s, hold > 1 ? 1 : hold, s_answer_ms != 0);
    long_press_tick();
    autobri_tick(&s);   // 自动亮度（G2）：日夜两档、手机 #b；熄屏前暗屏在 screen_tick 里照旧
    screen_tick(&s);
    battery_tick(&s);
    // 「数据中断」：表盘自己画提示的（own_stale）交给表盘，其余的框架盖一层，以后新加的表盘也自动有
    bool stale = uk_nav_stale(&s);
    bool show = s_layer == LAYER_DIAL && stale && !s_cur->own_stale;
    if (show != s_stale_shown) {
        uk_alert_set(s_stale_ui, show ? "数据中断" : NULL);
        s_stale_shown = show;
    }
    static bool logged;
    if (stale != logged) {
        logged = stale;
        if (stale) ESP_LOGW(TAG, "数据中断：手机 %lld ms 没消息，导航心跳 %lld ms 没来（-1 = 没收到过）",
                            (long long)(uk_now_ms - s.phone_msg_ms), s.nav_alive_ms ? (long long)(uk_now_ms - s.nav_alive_ms) : -1LL);
        else ESP_LOGI(TAG, "数据中断解除");
    }
    if (s_layer != LAYER_DIAL) return;
    // 经停点、到达特效（G13）：像素风导航自己有到达页，不放
    fx_tick(&s, s_box, strcmp(s_cur->name, "pixel") == 0);

    // 「数据中断」是按时间变的，seq 不变也要重画一次
    bool anim = uk_now_ms < uk_anim_until;
    if (!s_force && !anim && s.seq == s_seq && stale == s_stale) return;
    s_force = false;
    s_seq = s.seq;
    s_stale = stale;
    s_cur->update(&s);
}

static void ui_fn(ride_state_t *s, void *ctx)
{
    s->ui_mode = (int8_t)s_app;
    s->ui_dial = (int8_t)s_dial;
}

// 删掉当前页（表盘或菜单），换一个空容器
static void new_box(void)
{
    if (s_layer == LAYER_PICK) pal_flush();   // 离开选择页（进表盘、回主页、超时）：选择页里换过的配色这时才存
    s_boot_ms = 0;
    if (s_cur && s_cur->destroy) s_cur->destroy();
    s_cur = NULL;
    if (s_box) lv_obj_delete(s_box);
    s_box = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(s_box);
    lv_obj_remove_flag(s_box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_box, UK_W, UK_W);
    lv_obj_move_background(s_box);   // 弹出层和手势层留在上面
}

// 建当前表盘（也是从菜单回表盘的唯一出口）
static void show(void)
{
    new_box();
    s_layer = LAYER_DIAL;
    s_cur = g_apps[s_app].dials[s_dial];
    if (s_cur->side == DIAL_MAIN) s_home = s_dial;
    s_side_ms = uk_now_ms;
    uk_anim_until = 0;
    ESP_LOGI(TAG, "表盘：%s 模式第 %d 个 %s", mode_name((ride_mode_t)s_app), s_dial, s_cur->name);
    // 地图订阅（G,MS）跟着表盘走：地图表盘建的时候自己报样式；建完还没有地图对象 = 不是地图表盘，这时才发 G,MS,0。
    // 旧表盘删掉时不发，所以地图表盘换地图表盘只有一条新样式，手机不先停再起（docs/operation-logic.md「地图订阅」）
    uk_map_dial_begin();
    s_cur->create(s_box);
    uk_map_dial_end();
    s_force = true;
    ride_state_update(ui_fn, NULL);
    // 回报手机（只在扩展 App 连着时真发）：侧页不算表盘
    if (s_app != s_told_mode) s3link_report_mode(s_app);
    if (s_cur->side == DIAL_MAIN && (s_app != s_told_mode || s_dial != s_told_dial)) {
        s3link_report_dial(s_app, s_dial);
        s_told_dial = s_dial;
    }
    s_told_mode = s_app;
}

static int wrap(int v, int n) { return (v % n + n) % n; }

static void open_pick(int mode, int dial)
{
    new_box();
    ride_map_trim(1);   // 选择页要 5 张缩略图（各 80 KB）：上一帧（A8，只是过渡用）先让出来
    ESP_LOGI(TAG, "选择页：%s 模式", mode_name((ride_mode_t)mode));
    s_layer = LAYER_PICK;
    s_menu_ms = esp_timer_get_time() / 1000;
    menu_pick_create(s_box, mode, dial);
}

static void open_home(void)
{
    new_box();
    s_layer = LAYER_HOME;
    s_menu_ms = esp_timer_get_time() / 1000;
    menu_home_create(s_box, s_first ? -1 : s_app);
    menu_home_countdown(1000, -1);
}

// 某个模式的选择页停在哪：当前模式停在当前主表盘（在侧页上就是来侧页之前那个），别的模式停在它上次的表盘
static int pick_start(int mode) { return mode == s_app ? s_home : load_dial(mode); }

// 长按回上一层：表盘 → 选择页 → 主页；主页上长按不做事
static void go_up(void)
{
    if (s_layer == LAYER_DIAL) {
        autopage_climb_manual(&s_climb);   // 手动操作过：这段坡不再自动切（P2）
        open_pick(s_app, s_home);
    } else if (s_layer == LAYER_PICK) {
        open_home();
    }
}

void app_request_picker(int mode) { s_req_pick = mode; }
void app_request_home(void) { s_req_home = true; }

// 处理表盘的请求：在表盘的点按回调返回之后才删表盘
static void take_request(void)
{
    if (s_req_pick == -2) return;
    int m = s_req_pick < 0 || s_req_pick >= g_app_count ? s_app : s_req_pick;
    s_req_pick = -2;
    autopage_climb_manual(&s_climb);
    open_pick(m, pick_start(m));
}

// 选择页点中了：这时才真正换模式、换表盘、存 NVS、回报手机（同一个也回报，App 以回报为准）
static void commit(int mode, int dial)
{
    autopage_climb_manual(&s_climb);
    if (mode != s_app || s_first) {
        ESP_LOGI(TAG, "选择页进入：切模式 %s → %s", mode_name((ride_mode_t)s_app), mode_name((ride_mode_t)mode));
        s_app = mode;
        mode_save((ride_mode_t)mode);
        s_first = false;
    }
    s_dial = dial;
    mode_dial_save((ride_mode_t)mode, dial);
    s_told_mode = s_told_dial = -1;
    show();
}

// 选择页点配色（胶囊 = 下一套，圆点 = 那一套）：马上改配色变量、换预览、胶囊亮一下；
// 存 NVS 和回报 G,P 攒到离开选择页时一次做（pal_flush），连点十下不写十次 flash
static void set_pal(int p)
{
    int m = menu_pick_mode(), d = menu_pick_dial();
    const dial_t *t = g_apps[m].dials[d];
    if (!has_pal(t) || p < 0 || p >= t->pal_n) return;
    menu_pick_flash();
    if (p == *t->pal) return;
    *t->pal = p;
    if (d < PAL_DIRTY_N) s_pal_dirty[d / 8] |= (uint8_t)(1u << (d % 8));
    menu_pick_refresh();
}

// 开机或换 app 时用存下的表盘；存的是侧页（或越界）就用第 0 个
static int load_dial(int app)
{
    int d = wrap(mode_dial_load((ride_mode_t)app), g_apps[app].dial_count);
    return list_keep(app, g_apps[app].dials[d]->side == DIAL_MAIN ? d : 0);   // 不在表盘列表里：列表第一个
}

// 左右滑换到的表盘：按表盘列表的顺序转（没定过 = 左右滑的圈去掉 Beta，侧页挂在 M01 两边），docs/operation-logic.md 3.1、3.6
static int next_dial(int step)
{
    unsigned char l[DLIST_MAX];
    int ln = dial_pref_get(s_app, l, NULL);
    int nd = dial_main_count(s_app) ? dlist_step(l, ln, s_dial, step) : -1;
    return nd >= 0 && nd < g_apps[s_app].dial_count ? nd : wrap(s_dial + step, g_apps[s_app].dial_count);
}

// ---- 跟手换表盘（G15，docs/operation-logic.md 10.13）----
// 横拖一开始：旧表盘截图（PSRAM），删掉旧表盘、建新表盘再截一张，新表盘本身先藏起来；拖动时只挪两张截图。
// 松手按手速滑完：换成了就删截图、露出新表盘；弹回就重建旧表盘。任何时候内部 RAM 里只有一个表盘的对象，
// 代价是两张截图各约 424 KB PSRAM、拖动时画面是开拖那一刻的（数字不走），开拖那一下要多画两帧。
// 截图申请不到就退回原来的做法（滑完才换）
typedef struct {
    bool on, failed, anim;
    int dir;                    // 手指往左 -1（下一个表盘），往右 +1（上一个）
    int old_dial, dx;
    lv_draw_buf_t *buf[2];      // 0 旧表盘，1 新表盘
    lv_obj_t *img[2];
    int16_t hx[6];              // 最近几次的手指 x 和时间，松手时算手速
    int64_t ht[6];
    int hn;
} swipe_t;
static swipe_t s_sw;

static void swipe_place(int dx)
{
    s_sw.dx = dx;
    lv_obj_set_x(s_sw.img[0], dx);
    lv_obj_set_x(s_sw.img[1], dx - s_sw.dir * UK_W);
}

static void swipe_free(void)
{
    for (int i = 0; i < 2; i++) {
        if (s_sw.img[i]) lv_obj_delete(s_sw.img[i]);
        if (s_sw.buf[i]) lv_draw_buf_destroy(s_sw.buf[i]);
        s_sw.img[i] = NULL;
        s_sw.buf[i] = NULL;
    }
    s_sw.on = s_sw.anim = false;
}

static void swipe_finish(bool commit)
{
    if (commit) {
        if (g_apps[s_app].dials[s_dial]->side == DIAL_MAIN) mode_dial_save((ride_mode_t)s_app, s_dial);
    } else {
        s_dial = s_sw.old_dial;
        show();
    }
    lv_obj_remove_flag(s_box, LV_OBJ_FLAG_HIDDEN);
    swipe_free();
    tick(NULL);
}

static void swipe_anim_cb(lv_anim_t *a, int32_t v) { (void)a; swipe_place(v); }
static void swipe_anim_done(lv_anim_t *a) { swipe_finish(lv_anim_get_user_data(a) != NULL); }

// 开拖。返回 false = 没跟手（截图失败或不该跟手），这次按压照旧走 on_gesture
static bool swipe_begin(int dx)
{
    if (s_layer != LAYER_DIAL || popup_on() || panel_is_open() || !disp_is_on() || g_apps[s_app].dial_count < 2) return false;
    int64_t t0 = esp_timer_get_time();
    lv_draw_buf_t *b0 = uk_snap(s_box);
    if (!b0) {
        ESP_LOGW(TAG, "跟手换表盘：截图申请不到（PSRAM 最大块 %u B），这次滑完再换",
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
        return false;
    }
    s_sw = (swipe_t){.on = true, .dir = dx < 0 ? -1 : 1, .old_dial = s_dial};
    s_sw.buf[0] = b0;
    uk_show(s_ring, false);
    autopage_climb_manual(&s_climb);   // 手动切过：这段坡不再自动切（P2）
    s_dial = next_dial(dx < 0 ? 1 : -1);
    show();
    tick(NULL);   // 新表盘先吃一次当前状态再截图
    s_sw.buf[1] = uk_snap(s_box);
    lv_obj_add_flag(s_box, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < 2; i++) {
        s_sw.img[i] = lv_image_create(lv_screen_active());
        lv_obj_remove_flag(s_sw.img[i], LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        if (s_sw.buf[i]) lv_image_set_src(s_sw.img[i], s_sw.buf[i]);
        lv_obj_move_to_index(s_sw.img[i], 1 + i);   // 紧贴在表盘容器上面：弹出层、手势层还在上面
    }
    if (!s_sw.buf[1]) {   // 新表盘截不了：直接换过去（同原来的滑完才换）
        swipe_finish(true);
        return true;
    }
    swipe_place(dx);
    ESP_LOGI(TAG, "跟手换表盘：%s → %s，开拖用了 %d ms", g_apps[s_app].dials[s_sw.old_dial]->name, s_cur->name,
             (int)((esp_timer_get_time() - t0) / 1000));
    return true;
}

static void swipe_move(int dx, int64_t now)
{
    // 只在开拖的方向上跟：往回拉最多拉回原位
    dx = s_sw.dir < 0 ? LV_CLAMP(-UK_W, dx, 0) : LV_CLAMP(0, dx, UK_W);
    if (dx != s_sw.dx) swipe_place(dx);
    if (s_sw.hn == 6) {
        memmove(s_sw.hx, s_sw.hx + 1, sizeof s_sw.hx - sizeof s_sw.hx[0]);
        memmove(s_sw.ht, s_sw.ht + 1, sizeof s_sw.ht - sizeof s_sw.ht[0]);
        s_sw.hn = 5;
    }
    s_sw.hx[s_sw.hn] = (int16_t)dx;
    s_sw.ht[s_sw.hn++] = now;
}

static void swipe_release(int64_t now)
{
    float v = 0;   // 松手前约 80 ms 的手速，朝换表盘的方向为正
    for (int i = 0; i < s_sw.hn; i++)
        if (now - s_sw.ht[i] <= 80 && s_sw.ht[s_sw.hn - 1] > s_sw.ht[i]) {
            v = (s_sw.hx[s_sw.hn - 1] - s_sw.hx[i]) / (float)(s_sw.ht[s_sw.hn - 1] - s_sw.ht[i]) * -s_sw.dir;
            break;
        }
    int dist = abs(s_sw.dx);
    bool commit = gest_swipe_commit(dist, v, UK_W);
    int to = commit ? s_sw.dir * UK_W : 0;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &s_sw);
    lv_anim_set_values(&a, s_sw.dx, to);
    lv_anim_set_duration(&a, gest_swipe_ms(to - s_sw.dx, v));
    lv_anim_set_custom_exec_cb(&a, swipe_anim_cb);
    lv_anim_set_completed_cb(&a, swipe_anim_done);
    lv_anim_set_user_data(&a, commit ? (void *)1 : NULL);
    s_sw.anim = true;
    lv_anim_start(&a);
}

// 还在滑的时候又按下：立刻滑完
static void swipe_cut(void)
{
    if (!s_sw.anim) return;
    lv_anim_t *a = lv_anim_get(&s_sw, NULL);
    bool commit = a && lv_anim_get_user_data(a) != NULL;
    lv_anim_delete(&s_sw, NULL);
    swipe_finish(commit);
}

// 左右滑：表盘上 = 同一 app 换表盘。上下滑不做事（切模式只在主页，或手机）。
// 选择页不走这里：它自己跟手拖（on_touch 里 menu_pick_drag），上下换类、左右翻。
// 弹出层、快捷面板开着时不换
static void on_gesture(lv_event_t *e)
{
    lv_indev_t *in = lv_indev_active();
    if (!s_down || popup_on() || panel_is_open() || s_sw.on) return;   // 跟手拖着的时候由 on_touch 管
    lv_dir_t d = lv_indev_get_gesture_dir(in);
    if ((d != LV_DIR_LEFT && d != LV_DIR_RIGHT) || s_layer != LAYER_DIAL) return;
    s_down = false;
    lv_indev_wait_release(in);
    uk_show(s_ring, false);
    autopage_climb_manual(&s_climb);   // 手动切过：这段坡不再自动切（P2）
    s_dial = next_dial(d == LV_DIR_LEFT ? 1 : -1);
    if (g_apps[s_app].dials[s_dial]->side == DIAL_MAIN) mode_dial_save((ride_mode_t)s_app, s_dial);
    show();
    tick(NULL);
}

// 菜单里的点按
static void menu_tap(int x, int y)
{
    s_menu_ms = esp_timer_get_time() / 1000;
    if (s_layer == LAYER_HOME) {
        int m = menu_home_hit(x, y);
        open_pick(m, pick_start(m));
        return;
    }
    int h = menu_pick_hit(x, y);
    if (h >= MENU_HIT_PAL_DOT) {   // 点中第几个配色圆点：直接跳到那一套
        set_pal(h - MENU_HIT_PAL_DOT);
        return;
    }
    switch (h) {
    case MENU_HIT_ENTER: commit(menu_pick_mode(), menu_pick_dial()); break;
    case MENU_HIT_PREV: menu_pick_step(-1); break;
    case MENU_HIT_NEXT: menu_pick_step(1); break;
    case MENU_HIT_PAL: set_pal(menu_pick_pal_next()); break;
    default: break;
    }
}

static void on_touch(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING && code != LV_EVENT_RELEASED &&
        code != LV_EVENT_PRESS_LOST)
        return;
    lv_point_t p;
    lv_indev_get_point(lv_indev_active(), &p);
    int64_t now = esp_timer_get_time() / 1000;
    if (code == LV_EVENT_PRESSED) {
        swipe_cut();
        s_sw.failed = false;
        s_down = true;
        s_down_ms = s_touch_ms = now;
        s_p0 = s_p1 = p;
        if (s_layer != LAYER_DIAL) s_menu_ms = now;
        if (s_layer == LAYER_PICK) menu_pick_press();
        if (s_boot_ms) {   // 碰了主页：停止倒数，等用户点
            s_boot_ms = 0;
            menu_home_countdown(1000, -1);
        }
    } else if (code == LV_EVENT_PRESSING) {
        s_p1 = p;
        if (s_sw.on && !s_sw.anim) swipe_move(p.x - s_p0.x, now);
        else if (s_down && !s_sw.on && !s_sw.failed && s_layer == LAYER_DIAL && gest_swipe_start(p.x - s_p0.x, p.y - s_p0.y)) {
            if (swipe_begin(p.x - s_p0.x)) swipe_move(p.x - s_p0.x, now);
            else s_sw.failed = true;
        }
        if (s_down && s_layer == LAYER_PICK && !popup_on() && !panel_is_open()) {
            menu_pick_drag(p.x - s_p0.x, p.y - s_p0.y, now);
            if (menu_pick_dragging()) s_menu_ms = now;
        }
        long_press_tick();
    } else if (code == LV_EVENT_RELEASED) {
        if (s_sw.on && !s_sw.anim) {
            swipe_move(p.x - s_p0.x, now);
            swipe_release(now);
            s_down = false;
            s_touch_ms = now;
            return;
        }
        bool tap = s_down && gest_is_tap(now - s_down_ms, p.x - s_p0.x, p.y - s_p0.y);
        bool was = s_down;
        s_down = false;
        s_touch_ms = now;
        uk_show(s_ring, false);
        if (s_layer == LAYER_PICK) {   // 选择页：点按先把没拖成的那点偏移弹回，再按点按处理；否则松手吸附
            if (tap || !was) menu_pick_cancel();
            else menu_pick_release(now);
        }
        if (tap && !popup_on() && s_layer != LAYER_DIAL) {
            menu_tap(s_p0.x, s_p0.y);
        } else if (tap && !popup_on() && s_cur->tap) {
            int before = has_pal(s_cur) ? *s_cur->pal : -1;
            s_cur->tap(s_p0.x, s_p0.y);
            // 点按换了配色：存下来，回报手机
            if (has_pal(s_cur) && *s_cur->pal != before) {
                mode_pal_save((ride_mode_t)s_app, s_dial, *s_cur->pal);
                s3link_report_pal(s_app, s_dial, *s_cur->pal);
            }
            take_request();   // 表盘点按里请求了回菜单（「Back to menu」）：表盘的回调已经返回，现在切
        } else if (tap && popup_on()) {
            // 弹出层上的点按只用来关通知，不传给表盘、菜单（来电页按住接听在 tick 里，不看点按）
            if (popup_tap()) s_popped = false;
        }
    } else if (code == LV_EVENT_PRESS_LOST) {
        if (s_sw.on && !s_sw.anim) swipe_release(now);
        s_down = false;
        uk_show(s_ring, false);
        if (s_layer == LAYER_PICK) menu_pick_cancel();
    }
}

void app_init(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    s_first = !mode_saved();
    s_app = wrap(mode_load(), g_app_count);
    dial_pref_init();
    s_dl_gen = dial_pref_gen();
    s_dial = load_dial(s_app);
    s_home = s_dial;
    load_pals();

    thumb_set_reclaim(ride_map_trim);
    s_stale_ui = uk_alert(scr, &font_cnb_24, 96);   // 建在弹出层之前：来电、配对盖在它上面
    uk_alert_set(s_stale_ui, NULL);
    s_pop = popup_create(scr);
    s_low_batt = uk_label(lv_layer_top(), &font_cn_24, 0xFF4040, LV_ALIGN_TOP_MID, 0, 32);
    lv_obj_add_flag(s_low_batt, LV_OBJ_FLAG_HIDDEN);

    // 全屏透明手势层：所有按下都落在它上面，表盘里的对象不用管触摸
    lv_obj_t *touch = lv_obj_create(scr);
    lv_obj_remove_style_all(touch);
    lv_obj_remove_flag(touch, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(touch, UK_W, UK_W);
    lv_obj_add_event_cb(touch, on_gesture, LV_EVENT_GESTURE, NULL);
    lv_obj_add_event_cb(touch, on_touch, LV_EVENT_ALL, NULL);

    // 长按进度环：在手势层之上、不接触摸，快捷面板（lv_layer_top）盖住它
    s_ring = uk_arc(scr, RING_R, 8, 270, 360, 0x303030, 0xFFFFFF);
    lv_obj_set_style_arc_rounded(s_ring, true, LV_PART_INDICATOR);
    lv_obj_set_align(s_ring, LV_ALIGN_TOP_LEFT);
    uk_show(s_ring, false);

    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in)) {
        if (lv_indev_get_type(in) != LV_INDEV_TYPE_POINTER) continue;
        s_pointer = in;
        lv_indev_add_event_cb(in, on_pointer, LV_EVENT_PRESSED, NULL);
        lv_indev_add_event_cb(in, on_pointer, LV_EVENT_RELEASED, NULL);
        break;
    }
    s_activity_ms = esp_timer_get_time() / 1000;
    // 开机先出主页：存过模式就倒数 3 秒后进上次的表盘，没存过就停在主页等选
    open_home();
    if (!s_first) {
        s_boot_ms = s_menu_ms;
        // devlink 发起的重启（OTA、reboot 命令）和崩溃、看门狗、欠压重启：起点放到负数（0 表示不在倒数），
        // 下面 tick 第一拍就到点进表盘。重启不是人开的机，不该再走一遍开机页
        esp_reset_reason_t rr = esp_reset_reason();
        bool crash = rr == ESP_RST_PANIC || rr == ESP_RST_INT_WDT || rr == ESP_RST_TASK_WDT || rr == ESP_RST_WDT ||
                     rr == ESP_RST_BROWNOUT;
        if (crash) ESP_LOGW(TAG, "异常重启（复位原因 %d）：直接回表盘", rr);
        if (devlink_quick_boot() || crash) s_boot_ms = -BOOT_MS;
        menu_home_countdown(0, BOOT_MS / 1000);
    }
    s_told_mode = s_app;   // 开机还没进表盘：先不回报，进表盘（show）时再报；G,H 里本来就带模式和表盘
    s_told_dial = s_dial;
    ride_state_update(ui_fn, NULL);   // 蓝牙按 ui_mode 连设备：倒数期间就按上次的模式连
    tick(NULL);
    lv_timer_create(tick, 100, NULL);
}

#if CONFIG_S3GATE_PERF
#include "perf.h"
// 性能测试（perf.c）：按名字找主表盘、直接进某个表盘（不存 NVS，测完原样回去），编码 模式<<8 | 下标
int app_perf_find(const char *name)
{
    for (int a = 0; a < g_app_count; a++)
        for (int d = 0; d < g_apps[a].dial_count; d++)
            if (strcmp(g_apps[a].dials[d]->name, name) == 0) return a << 8 | d;
    return -1;
}

int app_perf_current(void) { return s_app << 8 | s_dial; }

void app_perf_open(int code)
{
    s_app = code >> 8;
    s_dial = code & 0xFF;
    show();
}
#endif
