#pragma once
// 表盘选择页的预览图：每个主表盘每套配色一张 200×200 的 JPEG（tools/gen_thumbs.sh 生成 thumbs.c）。
#include <stdint.h>

#define THUMB_PX 200

typedef struct {
    uint8_t mode, dial, pal;
    uint32_t len;
    const uint8_t *jpg;
} thumb_t;

extern const thumb_t g_thumbs[];
extern const int g_thumb_count;
