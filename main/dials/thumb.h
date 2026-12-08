#pragma once
// 选择页预览图：把编进固件的 JPEG（thumbs.h）解码成 RGB565，最近 THUMB_CACHE 张留在内存里。
#include "lvgl.h"
#include "thumbs.h"

#define THUMB_CACHE 5

// 返回能直接给 lv_image_set_src 的图（THUMB_PX × THUMB_PX）；没有这张图或解码失败返回 NULL。
// 返回的图在后面第 THUMB_CACHE 次解码新图之前一直有效。只在 LVGL 线程里调。
const lv_image_dsc_t *thumb_get(int mode, int dial, int pal);
// 已经在缓存里就返回它（算一次「用到」），不在就返回 NULL，不解码。
// 选择页先对要显示的每张调一遍这个，再对没命中的调 thumb_get：新解码只会挤掉这次用不到的旧图
const lv_image_dsc_t *thumb_cached(int mode, int dial, int pal);
// 在后台（核 0）先把这张解好，之后 thumb_get 拿到它不用再解。已经在缓存里或在解就不做事。只在 LVGL 线程里调
void thumb_prefetch(int mode, int dial, int pal);
// 放掉全部缓存的内存（选择页关掉时调，PSRAM 还给地图等）。之前返回的图都失效
void thumb_free_all(void);
// 缩略图分配失败时请别的模块让内存：fn(level) 放掉能放的，返回放掉的字节数（level 1、2 依次更狠）。app.c 设成 ride_map_trim
void thumb_set_reclaim(size_t (*fn)(int level));
// 缩略图现在占的字节（缓存 + 预解码槽），内存日志用
size_t thumb_bytes(void);
// 最近一次真解码（没命中缓存）花的微秒数，-1 = 还没解码过
int thumb_last_decode_us(void);
