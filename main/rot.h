#pragma once
#include <stdint.h>

// 把一帧未旋转的画面按任意角度转好，逐段写进发送缓冲。纯计算，不碰硬件。
// 屏幕上的点 p 取画面上的点 R(-deg)·(p - 中心) + 中心，双线性插值；圆外涂黑。
// 输出按屏幕要求高字节在前。

typedef struct {
    int deg;          // 画面顺时针旋转角度
    int32_t cos16;    // Q16
    int32_t sin16;
} rot_t;

void rot_set(rot_t *r, int deg);

// 屏幕第 y0 行起的 rows 行 → dst（W*rows 个像素）。src 是 W×W 的 RGB565 画面。
// 每行只依赖自己的行号，任意切开分给几个核各算一段，拼起来和一次算完逐位相同。
void rot_fill(const uint16_t *src, int W, int y0, int rows, const rot_t *r, uint16_t *dst);

// 这个角度要逐点双线性（不是 0/90/180/270°）：整屏要几十毫秒，值得两个核分着算。
static inline int rot_is_slow(const rot_t *r) { return r->deg % 90 != 0; }

// 画面上 [x1,x2]×[y1,y2] 这块变了，屏幕上哪几行要重送（含双线性取到的邻点，已扩够取整误差）。
void rot_rows(const rot_t *r, int W, int x1, int y1, int x2, int y2, int *lo, int *hi);

// 触摸点（屏幕坐标）换回画面坐标。
void rot_point(const rot_t *r, int W, int sx, int sy, int *cx, int *cy);
