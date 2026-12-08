/*******************************************************************************
 * Size: 14 px
 * Bpp: 4
 * Opts: --no-compress --no-prefilter --format lvgl --lv-include lvgl.h --lv-font-name font_rcb_14 --size 14 --bpp 4 --font tools/fonts/RobotoCondensed-Bold.ttf --symbols km/h -o main/fonts/font_rcb_14.c
 ******************************************************************************/

#ifdef LV_LVGL_H_INCLUDE_SIMPLE
#include "lvgl.h"
#else
#include "lvgl.h"
#endif

#ifndef FONT_RCB_14
#define FONT_RCB_14 1
#endif

#if FONT_RCB_14

/*-----------------
 *    BITMAPS
 *----------------*/

/*Store the image of the glyphs*/
static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {
    /* U+002F "/" */
    0x0, 0x1f, 0x40, 0x6, 0xf0, 0x0, 0xac, 0x0,
    0xe, 0x70, 0x2, 0xf3, 0x0, 0x6f, 0x0, 0xb,
    0xb0, 0x0, 0xf7, 0x0, 0x3f, 0x30, 0x7, 0xe0,
    0x0, 0xba, 0x0, 0x7, 0x30, 0x0,

    /* U+0068 "h" */
    0x5f, 0x90, 0x0, 0x5, 0xf9, 0x0, 0x0, 0x5f,
    0x90, 0x0, 0x5, 0xfb, 0xdf, 0x60, 0x5f, 0xfc,
    0xff, 0x5, 0xfa, 0xc, 0xf2, 0x5f, 0x90, 0xbf,
    0x35, 0xf9, 0xb, 0xf3, 0x5f, 0x90, 0xbf, 0x35,
    0xf9, 0xb, 0xf3, 0x5f, 0x90, 0xbf, 0x30,

    /* U+006B "k" */
    0x4f, 0xa0, 0x0, 0x4, 0xfa, 0x0, 0x0, 0x4f,
    0xa0, 0x0, 0x4, 0xfa, 0x1f, 0xf3, 0x4f, 0xa9,
    0xf8, 0x4, 0xfd, 0xfd, 0x0, 0x4f, 0xff, 0x80,
    0x4, 0xff, 0xfe, 0x0, 0x4f, 0xc9, 0xf7, 0x4,
    0xfa, 0x2f, 0xe0, 0x4f, 0xa0, 0xbf, 0x70,

    /* U+006D "m" */
    0x4f, 0xbd, 0xf7, 0x9f, 0xc1, 0x4f, 0xf9, 0xff,
    0xcc, 0xf7, 0x4f, 0xa0, 0xcf, 0x34, 0xfa, 0x4f,
    0xa0, 0xcf, 0x24, 0xfa, 0x4f, 0xa0, 0xcf, 0x24,
    0xfa, 0x4f, 0xa0, 0xcf, 0x24, 0xfa, 0x4f, 0xa0,
    0xcf, 0x24, 0xfa, 0x4f, 0xa0, 0xcf, 0x24, 0xfa
};


/*---------------------
 *  GLYPH DESCRIPTION
 *--------------------*/

static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {
    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0} /* id = 0 reserved */,
    {.bitmap_index = 0, .adv_w = 74, .box_w = 5, .box_h = 12, .ofs_x = 0, .ofs_y = -1},
    {.bitmap_index = 30, .adv_w = 110, .box_w = 7, .box_h = 11, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 69, .adv_w = 107, .box_w = 7, .box_h = 11, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 108, .adv_w = 166, .box_w = 10, .box_h = 8, .ofs_x = 0, .ofs_y = 0}
};

/*---------------------
 *  CHARACTER MAPPING
 *--------------------*/

static const uint16_t unicode_list_0[] = {
    0x0, 0x39, 0x3c, 0x3e
};

/*Collect the unicode lists and glyph_id offsets*/
static const lv_font_fmt_txt_cmap_t cmaps[] =
{
    {
        .range_start = 47, .range_length = 63, .glyph_id_start = 1,
        .unicode_list = unicode_list_0, .glyph_id_ofs_list = NULL, .list_length = 4, .type = LV_FONT_FMT_TXT_CMAP_SPARSE_TINY
    }
};

/*-----------------
 *    KERNING
 *----------------*/


/*Pair left and right glyphs for kerning*/
static const uint8_t kern_pair_glyph_ids[] =
{
    1, 1
};

/* Kerning between the respective left and right glyphs
 * 4.4 format which needs to scaled with `kern_scale`*/
static const int8_t kern_pair_values[] =
{
    -27
};

/*Collect the kern pair's data in one place*/
static const lv_font_fmt_txt_kern_pair_t kern_pairs =
{
    .glyph_ids = kern_pair_glyph_ids,
    .values = kern_pair_values,
    .pair_cnt = 1,
    .glyph_ids_size = 0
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
    .kern_dsc = &kern_pairs,
    .kern_scale = 16,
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
const lv_font_t font_rcb_14 = {
#else
lv_font_t font_rcb_14 = {
#endif
    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,    /*Function pointer to get glyph's data*/
    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,    /*Function pointer to get glyph's bitmap*/
    .line_height = 12,          /*The maximum line height required by the font*/
    .base_line = 1,             /*Baseline measured from the bottom of the line*/
#if !(LVGL_VERSION_MAJOR == 6 && LVGL_VERSION_MINOR == 0)
    .subpx = LV_FONT_SUBPX_NONE,
#endif
#if LV_VERSION_CHECK(7, 4, 0) || LVGL_VERSION_MAJOR >= 8
    .underline_position = -1,
    .underline_thickness = 1,
#endif
    .dsc = &font_dsc,          /*The custom font data. Will be accessed by `get_glyph_bitmap/dsc` */
#if LV_VERSION_CHECK(8, 2, 0) || LVGL_VERSION_MAJOR >= 9
    .fallback = NULL,
#endif
    .user_data = NULL,
};



#endif /*#if FONT_RCB_14*/

