#pragma once
// 菜单的两页（docs/operation-logic.md 第 2、3 节）：主页（三位一体，点车型）和表盘选择页（一次一个大预览）。
// 这里只管画和「点在哪」，进出、提交模式表盘、存 NVS、回报手机都在 app.c。
// 两页都建在调用方给的全屏容器里，容器删掉就没了；同一时刻只有一页。只在 LVGL 线程里调。
#include "lvgl.h"

// ---- 主页 ----
// cur_mode：当前模式，它的图标外面画一圈环；-1 = 第一次开机，还没有当前模式，不画环
void menu_home_create(lv_obj_t *parent, int cur_mode);
// 开机倒数：环走到 permille（0..1000），名字那行写「secs 秒后进入摩托」；secs < 0 = 不倒数（环画满、只写名字）
void menu_home_countdown(int permille, int secs);
// 点在 (x, y) 选的是哪个模式：整屏按标志的三条旋臂分成三块扇形
int menu_home_hit(int x, int y);

// ---- 表盘选择页 ----
// 两层：上下换类、左右在类里翻（分类和顺序见 main/dials/pick_nav.h），到头回弹。
// 有两套以上配色的表盘，底部一排配色圆点 + 「配色 2/3 >」胶囊：点胶囊换下一套，点圆点跳到那一套
// （命中结果 MENU_HIT_PAL_DOT + 第几套）。配色由调用方写进表盘的配色变量、再 menu_pick_refresh。
enum { MENU_HIT_NONE, MENU_HIT_ENTER, MENU_HIT_PREV, MENU_HIT_NEXT, MENU_HIT_PAL, MENU_HIT_PAL_DOT };
// mode 的选择页，停在 dial 上（dial 是侧页或越界时停在第一类第一个）。侧页不进选择页
void menu_pick_create(lv_obj_t *parent, int mode, int dial);
int menu_pick_mode(void);
int menu_pick_dial(void);        // 当前中间那个（registry 下标）
void menu_pick_step(int dir);    // 类里 1 下一个、-1 上一个，马上换（点两边用）；到头不动
void menu_pick_step_group(int dir);   // 1 下一类、-1 上一类，马上换；落在那类上次停的位置
void menu_pick_refresh(void);    // 配色变了，重画预览、圆点和胶囊
void menu_pick_flash(void);      // 胶囊亮 120 ms：点配色的按下反馈
int menu_pick_pal_next(void);    // 点胶囊该换到第几套：下一套，最后一套之后回第一套（没有配色返回 0）
int menu_pick_hit(int x, int y);
// 拖动（app.c 的触摸层喂进来）：按下、拖到 (dx, dy)（从按下点算，ms 是现在的毫秒）、松手、取消。
// 拖过 16 px 认横竖，之后跟手；松手按距离和速度决定翻页还是弹回，动画吸附。
// 点按（gest_is_tap）时调 cancel 再按点按处理，两者不冲突：点按要求移动 < 36 px，翻页要 ≥ 24 px 且甩得快或过 1/3 页。
// 在配色胶囊上横拖也是翻表盘，只有点按才换配色
void menu_pick_press(void);
void menu_pick_drag(int dx, int dy, int64_t ms);
bool menu_pick_dragging(void);   // 已经认了方向：长按不算
void menu_pick_release(int64_t ms);
void menu_pick_cancel(void);
