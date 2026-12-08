#pragma once
// 表盘列表：仪表上显示哪些表盘、按什么顺序（docs/operation-logic.md 3.6「表盘列表」）。纯函数，不碰 LVGL、NVS。
// 主机上测：test/test_dial_list.c。存 NVS、收发协议在 main/dial_pref.c、main/s3link.c，用在 main/menu.c、main/app.c。
//
// 列表里是 registry.c 的注册下标（= #SD、G,D 的序号、缩略图的键），按用户定的顺序；主表盘和侧页都可以放。
// 用户没定过（或定的列表清洗后一个主表盘都没有）就用默认列表：左右滑的圈去掉 Beta 表盘（编号表 beta: true）。
// 选择页只放列表里的主表盘，左右滑只在列表里转。
#include <stdbool.h>

#define DLIST_MAX 128                // = PICK_MAX_N
#define DLIST_CHUNK 32               // #SL、G,DL 一条最多带几个（2 位十六进制一个，一条 ≤ 80 字节）

// 清洗用户列表：只留在左右滑的圈里（主表盘或侧页，不是隐藏、不越界）的，去掉重复。
// 一个主表盘都不剩时返回 0（= 用默认列表），否则返回个数
int dlist_clean(int mode, const unsigned char *in, int n, unsigned char *out);
// 默认列表：圈的顺序，去掉 Beta 表盘；去掉以后一个主表盘都没有时用整圈。返回个数
int dlist_default(int mode, unsigned char *out);
// 生效的列表：user 清洗后不空用它，否则默认。返回个数
int dlist_eff(int mode, const unsigned char *user, int un, unsigned char *out);

bool dlist_has(const unsigned char *l, int n, int dial);
// 列表里第一个主表盘，没有 -1
int dlist_first_main(int mode, const unsigned char *l, int n);
// 当前表盘 dial 还在列表里且是主表盘就原样返回，否则返回列表里第一个主表盘（没有 -1）
int dlist_keep(int mode, const unsigned char *l, int n, int dial);
// 表盘上左右滑：在列表里往 dir（1 下一个、-1 上一个）走一步，首尾相接。
// dial 不在列表里：往后走到第一个，往前走到最后一个。列表空返回 -1
int dlist_step(const unsigned char *l, int n, int dial, int dir);

// 选择页分类 dlist_pick_tab 在 pick_nav.h（app.c 有自己的 pick_start，不能把 pick_nav.h 带进去）

// ---- 收 #SL 分片（每个模式一份）----
typedef struct {
    int total;                       // 这一份共几个；-1 = 没在收
    int got;                         // 收到了前几个
    unsigned char d[DLIST_MAX];
} dlist_rx_t;
void dlist_rx_reset(dlist_rx_t *r);
// 喂一片：total 共几个、off 这一片从第几个起、d[0..n)。off = 0 重新开始；接不上（off ≠ 已收、total 变了、越界）整份作废。
// 返回 1 = 收齐了（r->d[0..total) 就是整份），0 = 还没齐，-1 = 作废
int dlist_rx_feed(dlist_rx_t *r, int total, int off, const unsigned char *d, int n);
