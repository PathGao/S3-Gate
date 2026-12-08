// 电脑上预览表盘用的 LVGL 配置，尽量和 sdkconfig 里的一致（16 位色、默认浅色主题、同样的内置字体）。
#ifndef LV_CONF_H
#define LV_CONF_H
#define LV_COLOR_DEPTH 16
#define LV_USE_STDLIB_MALLOC LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB
#define LV_USE_OS LV_OS_NONE
#define LV_DRAW_SW_COMPLEX 1
#define LV_USE_FLOAT 0
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_20 1
#define LV_FONT_MONTSERRAT_28 1
#define LV_FONT_MONTSERRAT_48 1
#define LV_USE_THEME_DEFAULT 1
#define LV_THEME_DEFAULT_DARK 0
// 预览里用系统的 Arial Unicode 把中文渲染成 'B' 文字图片（模拟手机 App 发来的位图），固件不用
#define LV_USE_TINY_TTF 1
#define LV_USE_CANVAS 1
// 选择页预览图（main/dials/thumb.c），固件同样打开
#define LV_USE_TJPGD 1
#define LV_USE_LOG 1
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF 1
#endif
