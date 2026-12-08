/*******************************************************************************
 * Size: 16 px
 * Bpp: 4
 * Opts: --no-compress --no-prefilter --format lvgl --lv-include lvgl.h --lv-font-name font_cnk_16 --size 16 --bpp 4 --font tools/fonts/NotoSansSC-Black-sub.ttf --symbols km/h  -o main/fonts/font_cnk_16.c
 ******************************************************************************/

#ifdef LV_LVGL_H_INCLUDE_SIMPLE
#include "lvgl.h"
#else
#include "lvgl.h"
#endif

#ifndef FONT_CNK_16
#define FONT_CNK_16 1
#endif

#if FONT_CNK_16

/*-----------------
 *    BITMAPS
 *----------------*/

/*Store the image of the glyphs*/
static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {
    /* U+0020 " " */

    /* U+002F "/" */
    0x0, 0x5, 0xf8, 0x0, 0x8, 0xf4, 0x0, 0xc,
    0xf1, 0x0, 0xf, 0xd0, 0x0, 0x3f, 0x90, 0x0,
    0x7f, 0x60, 0x0, 0xaf, 0x20, 0x0, 0xef, 0x0,
    0x1, 0xfb, 0x0, 0x5, 0xf8, 0x0, 0x8, 0xf4,
    0x0, 0xc, 0xf1, 0x0, 0xf, 0xd0, 0x0, 0x3f,
    0xa0, 0x0, 0x6f, 0x60, 0x0, 0xaf, 0x30, 0x0,

    /* U+0068 "h" */
    0xdf, 0xf0, 0x0, 0x0, 0xd, 0xff, 0x0, 0x0,
    0x0, 0xdf, 0xf0, 0x0, 0x0, 0xd, 0xff, 0x3,
    0x64, 0x0, 0xdf, 0xeb, 0xff, 0xfb, 0xd, 0xff,
    0xff, 0xff, 0xf3, 0xdf, 0xf6, 0x9, 0xff, 0x6d,
    0xff, 0x0, 0x6f, 0xf7, 0xdf, 0xf0, 0x6, 0xff,
    0x7d, 0xff, 0x0, 0x6f, 0xf7, 0xdf, 0xf0, 0x6,
    0xff, 0x7d, 0xff, 0x0, 0x6f, 0xf7, 0xac, 0xc0,
    0x4, 0xcc, 0x50,

    /* U+006B "k" */
    0xdf, 0xf0, 0x0, 0x0, 0x0, 0xdf, 0xf0, 0x0,
    0x0, 0x0, 0xdf, 0xf0, 0x0, 0x0, 0x0, 0xdf,
    0xf0, 0x2, 0x55, 0x30, 0xdf, 0xf0, 0x1d, 0xff,
    0x30, 0xdf, 0xf0, 0xbf, 0xf5, 0x0, 0xdf, 0xf8,
    0xff, 0x70, 0x0, 0xdf, 0xff, 0xfd, 0x0, 0x0,
    0xdf, 0xff, 0xff, 0x50, 0x0, 0xdf, 0xfc, 0xdf,
    0xe1, 0x0, 0xdf, 0xf1, 0x5f, 0xf9, 0x0, 0xdf,
    0xf0, 0xc, 0xff, 0x40, 0xac, 0xb0, 0x3, 0xcc,
    0xa0,

    /* U+006D "m" */
    0x11, 0x0, 0x46, 0x40, 0x2, 0x65, 0x0, 0xdf,
    0xab, 0xff, 0xf9, 0x5f, 0xff, 0xd0, 0xdf, 0xff,
    0xff, 0xff, 0xff, 0xff, 0xf6, 0xdf, 0xf6, 0xb,
    0xff, 0xb1, 0x6f, 0xfa, 0xdf, 0xf0, 0x8, 0xff,
    0x50, 0x2f, 0xfa, 0xdf, 0xf0, 0x8, 0xff, 0x50,
    0x2f, 0xfb, 0xdf, 0xf0, 0x8, 0xff, 0x50, 0x2f,
    0xfb, 0xdf, 0xf0, 0x8, 0xff, 0x50, 0x2f, 0xfb,
    0xdf, 0xf0, 0x8, 0xff, 0x50, 0x2f, 0xfb, 0xdf,
    0xf0, 0x8, 0xff, 0x50, 0x2f, 0xfb
};


/*---------------------
 *  GLYPH DESCRIPTION
 *--------------------*/

static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {
    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0} /* id = 0 reserved */,
    {.bitmap_index = 0, .adv_w = 59, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 0, .adv_w = 99, .box_w = 6, .box_h = 16, .ofs_x = 0, .ofs_y = -3},
    {.bitmap_index = 48, .adv_w = 168, .box_w = 9, .box_h = 13, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 107, .adv_w = 162, .box_w = 10, .box_h = 13, .ofs_x = 1, .ofs_y = 0},
    {.bitmap_index = 172, .adv_w = 252, .box_w = 14, .box_h = 10, .ofs_x = 1, .ofs_y = 0}
};

/*---------------------
 *  CHARACTER MAPPING
 *--------------------*/

static const uint16_t unicode_list_0[] = {
    0x0, 0xf, 0x48, 0x4b, 0x4d
};

/*Collect the unicode lists and glyph_id offsets*/
static const lv_font_fmt_txt_cmap_t cmaps[] =
{
    {
        .range_start = 32, .range_length = 78, .glyph_id_start = 1,
        .unicode_list = unicode_list_0, .glyph_id_ofs_list = NULL, .list_length = 5, .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY
    }
};



/*--------------------
 *  ALL CUSTOM DATA
 *--------------------*/

#if LVGL_VERSION_MAJOR == 8
/*Store all the custom data of the font*/
static  lv_font_fmt_txt_glyph_cache_t cache;
#endif

#if LVGL_VERSION_MAJOR >= 8
static const lv_font_fmt_txt_dsc_t font_dsc = {
#else
static lv_font_fmt_txt_dsc_t font_dsc = {
#endif
    .glyph_bitmap = glyph_bitmap,
    .glyph_dsc = glyph_dsc,
    .cmaps = cmaps,
    .kern_dsc = NULL,
    .kern_scale = 0,
    .cmap_num = 1,
    .bpp = 4,
    .kern_classes = 0,
    .bitmap_format = 0,
#if LVGL_VERSION_MAJOR == 8
    .cache = &cache
#endif
};



/*-----------------
 *  PUBLIC FONT
 *----------------*/

/*Initialize a public general font descriptor*/
#if LVGL_VERSION_MAJOR >= 8
const lv_font_t font_cnk_16 = {
#else
lv_font_t font_cnk_16 = {
#endif
    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,    /*Function pointer to get glyph's data*/
    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,    /*Function pointer to get glyph's bitmap*/
    .line_height = 16,          /*The maximum line height required by the font*/
    .base_line = 3,             /*Baseline measured from the bottom of the line*/
#if !(LVGL_VERSION_MAJOR == 6 && LVGL_VERSION_MINOR == 0)
    .subpx = LV_FONT_SUBPX_NONE,
#endif
#if LV_VERSION_CHECK(7, 4, 0) || LVGL_VERSION_MAJOR >= 8
    .underline_position = -2,
    .underline_thickness = 1,
#endif
    .dsc = &font_dsc,          /*The custom font data. Will be accessed by `get_glyph_bitmap/dsc` */
#if LV_VERSION_CHECK(8, 2, 0) || LVGL_VERSION_MAJOR >= 9
    .fallback = NULL,
#endif
    .user_data = NULL,
};



#endif /*#if FONT_CNK_16*/

