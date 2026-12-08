#pragma once
// 表盘选择页的翻页逻辑（纯函数，不碰 LVGL）：上下换类，左右在类里翻，到头回弹不循环。
// 主机上测：test/test_pick_nav.c。画法和手势在 main/menu.c。
#include <stdbool.h>

#define PICK_MAX_G 16            // 最多几类
#define PICK_MAX_N 128           // 一个模式最多几个主表盘

typedef struct {
    int ng;                          // 几类（≥ 1 才能用）
    const char *name[PICK_MAX_G];    // 类名
    unsigned char start[PICK_MAX_G + 1];   // 第 g 类在 dial[] 里从 start[g] 到 start[g+1]
    unsigned char dial[PICK_MAX_N];  // registry 下标
} pick_tab_t;

typedef struct {
    int g, i;                    // 第 g 类第 i 个
} pick_pos_t;

// 按编号表（dial_codes.c）的分类建表；编号表里这个模式没有分类时 ng = 0
void pick_tab_codes(pick_tab_t *t, int mode);
// 只有一类：dials 按给的顺序（tools/try_dial.sh 只登记一个表盘、编号表对不上时用）
void pick_tab_flat(pick_tab_t *t, const char *name, const unsigned char *dials, int n);
// 按表盘列表 l[0..n)（registry 下标，main/dials/dial_list.h）建表，实现在 dial_list.c。
// custom = false（默认列表）：按编号表的类（类的顺序照系列 groups），类里按列表顺序；结果和以前的 pick_tab_codes 一样，只是少了 Beta。
// custom = true（用户定的顺序）：按列表顺序走，连着的同一类合成一段（侧页跳过不断段），所以上下、左右翻下来正好是用户排的顺序；
//   段数超过 PICK_MAX_G 时退成一段，名字用 flat_name。
void dlist_pick_tab(pick_tab_t *t, int mode, const unsigned char *l, int n, bool custom, const char *flat_name);

int pick_size(const pick_tab_t *t, int g);                 // 第 g 类几个，越界 0
int pick_dial(const pick_tab_t *t, pick_pos_t p);          // 注册下标，越界 -1
// 停在 dial 上；dial 不在表里（侧页、越界）停在第 0 类第 0 个
pick_pos_t pick_start(const pick_tab_t *t, int dial);
// 往 (dg, di) 走一步还在不在表里（dg、di 只有一个非零）。换类时落在 mem[新类]（没给 mem 时是第 0 个）
bool pick_can(const pick_tab_t *t, pick_pos_t p, int dg, int di);
pick_pos_t pick_step(const pick_tab_t *t, pick_pos_t p, int dg, int di, const unsigned char *mem);

// ---- 拖动 ----
#define PICK_FLIP_FRAC 3         // 拖过一页的 1/3 松手就翻
#define PICK_FLICK_PX 24         // 快甩：至少拖了 24 px
#define PICK_FLICK_V 350         // 且松手时速度 ≥ 350 px/s（往同一个方向）
#define PICK_RUBBER 3            // 到头了：拖 3 px 只动 1 px
// 松手时翻几页：off 是手指拖的距离（往右、往下为正），v 是松手时速度（px/s，同号同向），page 是一页多宽。
// 返回 +1 = 下一个（手指往左 / 往上拖），-1 = 上一个，0 = 弹回。can_next、can_prev 是那边有没有页
int pick_flip(int off, int v, int page, bool can_next, bool can_prev);
// 拖动时画面跟手移动多少：那边没有页时按 1/PICK_RUBBER 走，最多 page/4
int pick_follow(int off, int page, bool can_next, bool can_prev);

// ---- 配色：选择页底部的胶囊按钮和它上面那排圆点（只有两套以上配色才有）----
// 竖直方向（屏幕坐标，466 px 圆屏）：名字 274–306，圆点一排中心 322，胶囊 348–392。
// 热区：圆点那排 y 308–335，按圆点等分成段（每段 PICK_PAL_SEG_MIN–MAX 宽）；胶囊四周外扩 12 px = y 336–403、宽 204。
// 底边分页点最高处约 y 422（PICK_IDX_DEG 4° 一个），离胶囊热区 ≥ 10 px
#define PICK_PAL_DOTS_Y   322
#define PICK_PAL_DOTS_Y0  308
#define PICK_PAL_CAP_Y    348
#define PICK_PAL_CAP_W    180
#define PICK_PAL_CAP_H    44
#define PICK_PAL_CAP_PAD  12
#define PICK_PAL_SEG_MIN  32
#define PICK_PAL_SEG_MAX  60
#define PICK_PAL_SEG_ALL  360       // 一排圆点最多这么宽（套数多时每段 = 360 / n，不小于 32）
// 胶囊的热区（含外扩）：上沿、下沿（不含）、半宽
#define PICK_PAL_HIT_Y0   (PICK_PAL_CAP_Y - PICK_PAL_CAP_PAD)
#define PICK_PAL_HIT_Y1   (PICK_PAL_CAP_Y + PICK_PAL_CAP_H + PICK_PAL_CAP_PAD)
#define PICK_PAL_HIT_HW   (PICK_PAL_CAP_W / 2 + PICK_PAL_CAP_PAD)
// 底边分页点（类里第几个）：半径、间隔（度）、最多几个（汽车最大一类 14 个）
#define PICK_PG_R         219
#define PICK_IDX_DEG      4
#define PICK_IDX_MAX      14

int pick_pal_next(int cur, int n);        // 点胶囊：下一套，最后一套之后回第一套；n < 2 返回 cur
int pick_pal_seg(int n);                  // 一排 n 个圆点每段多宽
// 圆点那排里横坐标 dx（离屏幕中线）落在第几段；不在任何一段返回 -1
int pick_pal_dot_at(int dx, int n);
