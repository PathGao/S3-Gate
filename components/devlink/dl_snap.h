#pragma once
// 截屏打包（docs/devlink.md 第 1 节 SNAP）。纯逻辑，主机上测 test/test_dl_snap.c。
// 整帧 RGB565（LVGL 原生字节序，没转角度）每 2×2 取平均缩成一半，再按「相同像素连续几个」行程编码：
//   每段 3 字节：n u8（1–255）| 像素 u16 LE。表盘大片纯色，466 屏一张多半几十 KB，最坏 233×233×3 = 162,867 字节。
#include <stddef.h>
#include <stdint.h>

#define DL_SNAP_CAP(w) ((size_t)((w) / 2) * ((w) / 2) * 3)
// fb：w×w 像素。返回写进 out 的字节数；cap 不够返回 0
size_t dl_snap_pack(const uint16_t *fb, int w, uint8_t *out, size_t cap);
