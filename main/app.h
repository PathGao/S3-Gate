#pragma once
#include "lvgl.h"
#include "ride_state.h"
#include <string.h>

// 两层结构：app（一个模式）→ 一组表盘。左右滑动换同一 app 内的表盘；换 app 在菜单里（menu.c）：
// 主页（三位一体点车型）→ 表盘选择页 → 表盘，长按 0.8 秒回上一层（docs/operation-logic.md）。

// 侧页：主页左右两边的音乐页、天气页。不记进 NVS（开机总回主表盘），
// 导航中按规则自动回到上一个主表盘（app.c）。
// DIAL_HIDDEN：并进别的表盘、不再单独给人选的表盘（tools/dial_codes.json 里 hidden）。代码和注册位置留着（后面的序号不变），
// 不进选择页、左右滑和 App 的列表，手机 #SD 选它也不接；NVS 里存着它的，开机按非主表盘处理（回第一个）。
enum { DIAL_MAIN, DIAL_MUSIC, DIAL_WEATHER, DIAL_HIDDEN };

// 一个表盘。表盘的对象都建在 parent 下面，换表盘时框架删掉 parent，
// 所以 destroy 只在表盘自己另外申请了资源时才需要，一般填 NULL。
typedef struct {
    const char *name;
    void (*create)(lv_obj_t *parent);
    // create 之后马上调一次，之后 ride_state 的 seq 变了才调（或 uk_anim_until 没到时每 100ms 调）。
    // 只改变了的数字。
    void (*update)(const ride_state_t *s);
    void (*destroy)(void);
    void (*tap)(int x, int y);   // 可选：点按（按下和松开相距不到 36 像素），画布坐标
    uint8_t side;                // DIAL_MAIN / DIAL_MUSIC / DIAL_WEATHER / DIAL_HIDDEN
    // 可选：配色读写钩子。pal 指向表盘自己的配色下标（表盘里的 static 变量），pal_n 是配色套数；
    // pal_n < 2 = 没有配色。框架开机从 NVS 读回各表盘的配色写进 *pal（在 create 之前），点按之后
    // *pal 变了就存 NVS 并回报 G,P；手机 #SP 改配色时框架写 *pal 并重建当前表盘。表盘只在 create/tap 里读写它。
    int *pal;
    uint8_t pal_n;
    // 表盘自己画「数据中断」提示（位置、字体自己定）。没设的表盘由框架统一盖一层红圈提示（app.c）
    bool own_stale;
} dial_t;

typedef struct {
    const char *name;
    uint32_t color;              // 主色
    const dial_t *const *dials;
    int dial_count;
} app_t;

// 静态注册表（dials/registry.c）。下标和 ride_mode_t 一一对应。
extern const app_t g_apps[];
extern const int g_app_count;

// 弹出层（dials/popup.c）：来电、配对整屏盖在任何表盘上，结束后露出原来的表盘。
// 来电优先级低于配对。hold 是来电页按住的进度 0..1，answering 表示已请求接听。
lv_obj_t *popup_create(lv_obj_t *parent);
// 返回弹出层是否显示
bool popup_update(lv_obj_t *pop, const ride_state_t *s, float hold, bool answering);
#define POPUP_CALL_TIMEOUT_MS 120000   // 2 分钟没有新的 #i,1 就收起
bool popup_call_active(const ride_state_t *s);
// 通知（#SN）该不该显示：8 秒内、没被点掉（配对、来电盖住时 popup_update 不画它）
bool popup_note_active(const ride_state_t *s);
// 弹出层上的点按：正显示通知就关掉它（同一条不再出）并返回 true；来电、配对页不吃点按，返回 false
bool popup_tap(void);

// 日夜皮肤（C13）：有白天 / 夜间两套配色的表盘，日夜变的那一刻框架把配色切到对应一套（app.c，--replay 同样用）。
// 返回这个表盘在 night（0 白天 1 夜间）下该用的配色，不在表里返回 -1。bike_grid↔bike_cards 是两个表盘，不在这里
static inline int night_skin_pal(const dial_t *d, int night)
{
    static const struct { const char *name; uint8_t day, night; } T[] = {{"sunmoon", 0, 1}, {"turn", 0, 1}};
    for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++)
        if (d->pal && d->pal_n >= 2 && strcmp(d->name, T[i].name) == 0) {
            int p = night ? T[i].night : T[i].day;
            return p < d->pal_n ? p : -1;
        }
    return -1;
}

// 表盘在自己的 tap 里调：请求打开 mode 的表盘选择页（-1 = 当前模式，停在当前表盘上）。
// 框架等这次点按处理完才切页，表盘不能在自己的回调里把自己删掉（docs/operation-logic.md 5.1）
void app_request_picker(int mode);

// 快捷面板里点「换车型」：收起面板后回主页（三位一体），下一拍 10Hz 刷新里切
void app_request_home(void);

// 建界面、挂手势和 10Hz 刷新。调用方须持有 disp_lock。
void app_init(void);
