#pragma once
// 表盘共用的小部件：文字、圆弧、刻度、分段环、导航箭头。
// 角度一律用 LVGL 的约定：0° 在 3 点钟方向，顺时针增加。圆心是屏幕中心。
#include "lvgl.h"
#include "ride_state.h"
#include <stdio.h>
#include "motonav.h"

#define UK_W  466
#define UK_C  233     // 圆心 x = y

#define UK_MOTO 0xFF8A00
#define UK_BIKE 0x2ED47A
#define UK_CAR  0x3DA5FF
#define UK_GREY 0x7B7B7B
#define UK_DIM  0x2A2A2A

// main/fonts/ 下由 tools/gen_fonts.sh 生成
LV_FONT_DECLARE(font_num_150);   // 0-9 和 -，主数字
LV_FONT_DECLARE(font_num_96);    // 0-9 - . :
LV_FONT_DECLARE(font_num_64);
LV_FONT_DECLARE(font_cn_24);     // ASCII + 表盘里用到的汉字
LV_FONT_DECLARE(font_cn_32);
LV_FONT_DECLARE(font_px_8);      // 像素字体（unscii）
LV_FONT_DECLARE(font_px_12);
LV_FONT_DECLARE(font_px_16);
LV_FONT_DECLARE(font_px_24);
LV_FONT_DECLARE(font_px_32);
LV_FONT_DECLARE(font_px_40);
LV_FONT_DECLARE(font_px_48);
LV_FONT_DECLARE(font_px_56);
LV_FONT_DECLARE(font_px_96);     // 只有数字
// Roboto Condensed Bold 数字（空格 - . / 0-9 :），自行车表盘用，从 OpenRide 固件的字库原样拷来改了名，
// gen_fonts.sh 不重新生成它们。许可证见 main/fonts/OFL-RobotoCondensed.txt
LV_FONT_DECLARE(font_rc_107);
LV_FONT_DECLARE(font_rc_72);
LV_FONT_DECLARE(font_rc_56);
LV_FONT_DECLARE(font_mb_120);   // Montserrat Bold：粗体数字（汽车仪表的中心车速、数据框、刻度数字）
LV_FONT_DECLARE(font_mb_56);
LV_FONT_DECLARE(font_mb_44);
LV_FONT_DECLARE(font_mb_28);
LV_FONT_DECLARE(font_mb_20);
LV_FONT_DECLARE(font_rc_40);
// 同一字体自己生成的更大号（gen_fonts.sh，tools/fonts/RobotoCondensed-Bold.ttf）
LV_FONT_DECLARE(font_rcb_120);
LV_FONT_DECLARE(font_rcb_80);
LV_FONT_DECLARE(font_rcb_64);
// 粗体中文 Noto Sans SC Bold（字符集同 font_cn_*）
LV_FONT_DECLARE(font_cnb_24);
LV_FONT_DECLARE(font_cnb_32);
LV_FONT_DECLARE(font_sw_110);
LV_FONT_DECLARE(font_sw_20);
LV_FONT_DECLARE(font_bc_30);
LV_FONT_DECLARE(font_rcb_30);   // Roboto Condensed Bold 30，0-9 -
LV_FONT_DECLARE(font_lato_88);
LV_FONT_DECLARE(font_lato_60);
LV_FONT_DECLARE(font_mb_70);
LV_FONT_DECLARE(font_cnb_10);
LV_FONT_DECLARE(font_cnb_11);
LV_FONT_DECLARE(font_cnb_12);
LV_FONT_DECLARE(font_cnb_14);
LV_FONT_DECLARE(font_cnb_16);
LV_FONT_DECLARE(font_bc_140);  // Barlow Condensed Bold，0-9 -
LV_FONT_DECLARE(font_bc_40);   // Barlow Condensed Bold，0-9 . -
LV_FONT_DECLARE(font_mm_10);   // Montserrat Medium，0-9
LV_FONT_DECLARE(font_cnb_20);
LV_FONT_DECLARE(font_cn_20);
LV_FONT_DECLARE(font_rcb_20);  // Roboto Condensed Bold，只有 0-9 : % -
LV_FONT_DECLARE(font_rcb_21);  // Roboto Condensed Bold，0-9 . : - 空格 k m / h
LV_FONT_DECLARE(font_mxb_20);  // Montserrat ExtraBold，0-9 . - V J D M
LV_FONT_DECLARE(font_rcbk_20); // Roboto Condensed Black，0-9 . - V
LV_FONT_DECLARE(font_p5n_24);  // 收紧字距 5×7 像素字，3 px 点步进 16
LV_FONT_DECLARE(font_p5n_16);  // 2 px 点步进 11
LV_FONT_DECLARE(font_p5n_8);   // 1 px 点步进 5
LV_FONT_DECLARE(font_mxb_208); // Montserrat ExtraBold 208，0-9 -
LV_FONT_DECLARE(font_sw_180);  // S3GateWide-500 180，0-9 -
LV_FONT_DECLARE(font_smd_122); // S3GateSansMd（Liberation Sans 加粗）122，0-9 -：fuelring 大百分数，字高 86
LV_FONT_DECLARE(font_p6b_63);  // 6×9 粗笔点阵 63，0-9 :：每点 7 px，字高 63，数字步进 56、冒号步进 16（digiclock 时间）
LV_FONT_DECLARE(font_mbi_120); // Montserrat Bold 右倾 12°，0-9 -：数字高 85（bluearc 车速要约 92 高 → 用 128）
LV_FONT_DECLARE(font_mbi_128); // 同上 128：数字高 91
LV_FONT_DECLARE(font_mbi_40);  // 同上，0-9 - 空格 k m / h：数字高 28（bluearc 续航数字）
LV_FONT_DECLARE(font_mbi_20);  // 同上，0-9 - 空格 k m / h：数字高 14（bluearc km/h）
LV_FONT_DECLARE(font_ms6_105); // Montserrat SemiBold（wght 600）105，0-9 -：「0」高 76、笔画 14（subdial 车速）
LV_FONT_DECLARE(font_nsb_38);  // Noto Sans SC Bold 38，只有 0-9：数字高 28（nightclock 表盘数字）
LV_FONT_DECLARE(font_sw9_185); // S3GateWide-900（Orbitron Black）185，0-9 -：数字高 133、笔画 28、「9」宽 131（bars 车速）
LV_FONT_DECLARE(font_mbi_32);  // Montserrat Bold 右倾 12° 32，0-9 . % - K M / H：大写高 22（bars 的 KM/H）
LV_FONT_DECLARE(font_rcbi_40); // Roboto Condensed Bold 右倾 10° 40，0-9 . % -：数字高 29（bars 的 86%）
LV_FONT_DECLARE(font_ms6_48);  // Montserrat SemiBold 48，0-9 :：数字高 34、笔画 6（thickgreen 时间）
LV_FONT_DECLARE(font_heimd_188); // 思源黑体 Normal 加粗（S3GateHeiMd）188，0-9 -：「1」高 144、笔画 21（warn 车速）
LV_FONT_DECLARE(font_shs_40);  // 思源黑体 Normal 40，0-9 : -：数字高 29（warn 时间）
LV_FONT_DECLARE(font_dj_73);   // DejaVu Sans 73，0-9 -：数字高 54（compassclock 时间）
LV_FONT_DECLARE(font_ox5_64);  // Oxanium 500 64，0-9 -：数字高 45（led 车速）
LV_FONT_DECLARE(font_ox6_31);  // Oxanium 600 31，0-9 -：数字高 21（led 刻度数字）
LV_FONT_DECLARE(font_ox5_21);  // Oxanium 500 21，0-9：数字高 15（band 刻度数字）
LV_FONT_DECLARE(font_rcb_14);  // Roboto Condensed Bold 14，只有 k m / h（led 单位）
LV_FONT_DECLARE(font_mxb_170); // Montserrat ExtraBold 170，0-9 -：数字高 122（glow 车速）
LV_FONT_DECLARE(font_sbd_84);  // S3GateSansBd（Liberation Sans 加粗，顶替 Roboto Bold）84，0-9 -：数字高 63（fill 配色 1 车速）
LV_FONT_DECLARE(font_sw9_116); // S3GateWide-900 116，0-9 -：数字高 83、笔画 17–18（rainbow 车速）
LV_FONT_DECLARE(font_sw8_18);  // S3GateWide-800 18，只有 k m / h：k 高 14（rainbow 单位）
LV_FONT_DECLARE(font_nsb_79);  // Noto Sans SC Bold 79，0-9 -：数字高 58（whiteface 车速）
LV_FONT_DECLARE(font_shs_39);  // 思源黑体 Normal 39，0-8：数字高 29（whiteface 刻度数字）
LV_FONT_DECLARE(font_mb_82);   // Montserrat Bold 82，0-9 -：数字高 58（dense 车速）
LV_FONT_DECLARE(font_lato_31); // Lato Regular 31，0-9：数字高 23（dense 刻度数字）
LV_FONT_DECLARE(font_sw_47);   // S3GateWide-500 47，0-9：「6」34×34（radialclock 表盘数字）
LV_FONT_DECLARE(font_rjb_36);  // Rajdhani Bold 36，0-9 - : % ° C k m：数字高 23（infinity 读数）
LV_FONT_DECLARE(font_rjb_28);  // Rajdhani Bold 28，A B C D E F G H I M N O P R S T U W -：大写高 18（infinity 标签、星期）
LV_FONT_DECLARE(font_smd_198); // S3GateSansMd 198，0-9 -：数字高 142–144（limit 车速）
LV_FONT_DECLARE(font_smd_88);  // S3GateSansMd 88，0-9 -：cockpit 车速
LV_FONT_DECLARE(font_mb_128);  // Montserrat Bold 128，0-9 -：数字高 91–93（bluerpm 车速）
LV_FONT_DECLARE(font_lato_60d); // Lato Regular 60，0-9 . k m -：数字高 43（pointer 车速，比 font_lato_60 多「-」）
LV_FONT_DECLARE(font_ox4_31);  // Oxanium 400 31，0-9 : -：数字高 21（pointer 时间）
LV_FONT_DECLARE(font_ox4_34);  // Oxanium 400 34，0-9 : -：数字高 24（pointer 刻度数字）
LV_FONT_DECLARE(font_latob_60); // Lato Bold 60，0-9 . k m -：数字高 43（wire 距离）
LV_FONT_DECLARE(font_lato_24); // Lato Regular 24，只有 k m（wire 单位）
LV_FONT_DECLARE(font_bc_48);   // Barlow Condensed Bold 48，0-9 . -：数字高 34（graph 大数字）
LV_FONT_DECLARE(font_bc_30d);  // Barlow Condensed Bold 30，0-9 . -：数字高 21（比 font_bc_30 多 . -）
LV_FONT_DECLARE(font_bc_68);   // Barlow Condensed Bold 68，0-9 . -：数字高 48（graph 配色 1 底部两格）
LV_FONT_DECLARE(font_mxb_16);  // Montserrat ExtraBold，0-9 - K M / H
LV_FONT_DECLARE(font_cn_12);
LV_FONT_DECLARE(font_rcbi_130);  // Roboto Condensed Bold 右倾 10°，只有 0-9 -
LV_FONT_DECLARE(font_rcbi_46);
LV_FONT_DECLARE(font_cn_14);
// 5×7 点阵窄像素字（自画，tools/fonts/make_pixel5x7.py）：每字 5 点宽、7 点高，步进 6 点，1bpp 实心方点
// p5_8/16/24/32/40 字符集：可打印 ASCII 0x20-0x7E + °。带下伸字母，所以行高 8 点、基线离底 1 点（大写顶边位置和 7 点行高时一样）
LV_FONT_DECLARE(font_p5_8);   // 每点 1 px，字高 7，行高 8，步进 6（雷达距离、天气）
LV_FONT_DECLARE(font_p5_16);  // 每点 2 px，字高 14，行高 16，步进 12（音乐状态、页脚、天气）
LV_FONT_DECLARE(font_p5_24);  // 每点 3 px，字高 21，行高 24，步进 18（天气）
LV_FONT_DECLARE(font_p5_32);  // 每点 4 px，字高 28，行高 32，步进 24（音乐标题）
LV_FONT_DECLARE(font_p5_40);  // 每点 5 px，字高 35，行高 40，步进 30（汽车转速、水温）
LV_FONT_DECLARE(font_p5_56);  // 每点 7 px，字高 49，步进 42：0-9 - °（天气大温度）
LV_FONT_DECLARE(font_p5_88);  // 每点 11 px，字高 77，步进 66：0-9 - °（汽车主速）
// 4×7 窄数字（S3GatePixel4x7，同一脚本画的，照 07-复古LCD绿 的转速 5438）：每字 4 点宽，步进 5 点
LV_FONT_DECLARE(font_p4_40);  // 每点 5 px，字高 35，步进 25：0-9 -；° 是 3×3 空心方环（15×15 px，顶齐字顶），步进 20（汽车转速、水温）
LV_FONT_DECLARE(font_sw5_61);  // S3GateWide-500 61，0-9 -：数字高 45、「0」宽 45（sticker 车速）
LV_FONT_DECLARE(font_mxb_96);  // Montserrat ExtraBold 96，0-9 -（sunmoon 车速）
LV_FONT_DECLARE(font_mxb_40);  // Montserrat ExtraBold 40，0-9 - °（sunmoon 数据卡）
LV_FONT_DECLARE(font_lato_35); // Lato Regular 35，0-9 : -：数字高 25（racetrack 时间）
LV_FONT_DECLARE(font_lato_30); // Lato Regular 30，0-9 - ° C：数字高 21（racetrack 温度）
LV_FONT_DECLARE(font_lato_26); // Lato Regular 26，0-9 . -：数字高 19（racetrack 胎压）
LV_FONT_DECLARE(font_rjb_40);  // Rajdhani Bold 40，0-9 : -：数字高 26（wave 时间）
LV_FONT_DECLARE(font_rjb_23);  // Rajdhani Bold 23，0-9 % -：数字高 15（wave 百分比）
LV_FONT_DECLARE(font_ssm_72);  // S3GateSansMd 72，P R N D -：P 高 52（spotlight 档位）
LV_FONT_DECLARE(font_ox6_36);  // Oxanium 600 36，0-9 . -：数字高 24（gtarget G 值）
LV_FONT_DECLARE(font_p4_104);  // 4×7 点阵 104（每点 13 px），0-9 -：字 52×91，步进 65（pixelsunset 车速）
LV_FONT_DECLARE(font_p4_24);   // 4×7 点阵 24（每点 3 px），0-9 - . C V：字 12×21，步进 15，点步进 5（pixelsunset 小字）
LV_FONT_DECLARE(font_mb_33);   // Montserrat Bold 33，0-9 - ° P：数字高 23，「770」宽 63（skin 读数）
LV_FONT_DECLARE(font_rcbk_s86); // Roboto Condensed Black 右倾 6° 117，0-9 -：数字高 86（skin 夕阳车速）
LV_FONT_DECLARE(font_rcbk_s79); // Roboto Condensed Black 右倾 6° 107，0-9 -：数字高 79（skin 立绘车速）
LV_FONT_DECLARE(font_cnb_18);  // Noto Sans SC Bold 18，电压异常正 -：4 字 69×18（skin 电压状态）
LV_FONT_DECLARE(font_mb_155);  // Montserrat Bold 155，0-9 -：「0」94×113（camo 车速）
LV_FONT_DECLARE(font_mb_77);   // Montserrat Bold 77，P R N D -：「D」55×54（camo 档位）
LV_FONT_DECLARE(font_sw_79);   // S3GateWide 500 78，0-9 : -：数字高 56（spectrum 时间）
LV_FONT_DECLARE(font_djb_80);  // DejaVu Sans 加粗 77 单位 74，0-9 : -：「0」41×60，笔画 10–11（waveclock 时间）
LV_FONT_DECLARE(font_jo6_59);  // Jost SemiBold 59，0-9 . -：平顶数字高 43，圆字 44（bike_segment 车速、坡度）
LV_FONT_DECLARE(font_rm_56);   // Roboto Medium 56，0-9 . -：平顶数字高 40，圆字 42（moto_lightmap 距离）
LV_FONT_DECLARE(font_sw45_148); // S3GateWide 450 148，0-9 -：数字高 107（car_liquid 配色 1 车速）
LV_FONT_DECLARE(font_sw_26);   // S3GateWide 500 26，0-9 : -：数字高 19（car_liquid 配色 1 时间）
LV_FONT_DECLARE(font_lato_71); // Lato Regular 71，0-9 . -：平顶数字高 52，圆字 54（car_split 配色 2 距离）
LV_FONT_DECLARE(font_bcm_137);  // Barlow Condensed Medium 137，0-9 -：数字高 98（moto_gps 车速）
LV_FONT_DECLARE(font_bcm_40);   // Barlow Condensed Medium 40，0-9 . -：数字高 28（car_gcross 配色 1 刻度字）
LV_FONT_DECLARE(font_bcs_150);  // Barlow Condensed SemiBold 150，0-9 -：数字高 106（moto_fullring 车速）
LV_FONT_DECLARE(font_jbi5_117); // JetBrains Mono Italic 500 117，0-9 -，斜杠零：数字高 88（car_band 车速）
LV_FONT_DECLARE(font_jo5_173);  // Jost 500 173，0-9 -：数字高 121–123（car_graffiti 车速）
LV_FONT_DECLARE(font_cnm_14);   // Noto Sans CJK SC Medium 14，ASCII + 表盘汉字：比 font_cn_14 粗、比 font_cnb_14 细（car_white）
LV_FONT_DECLARE(font_cnk_16);   // Noto Sans SC Black 16，只有 k m / h 空格（car_glow 单位）
LV_FONT_DECLARE(font_mm_21);    // Montserrat Medium 21，0-9 - k m（car_minimal 续航）

// ---- 文字 ----
// 建一个居中对齐的 label，(x, y) 是相对 align 的偏移
lv_obj_t *uk_label(lv_obj_t *p, const lv_font_t *f, uint32_t color, lv_align_t align, int x, int y);
// 内容变了才改，避免无谓重画
void uk_text(lv_obj_t *l, const char *fmt, ...);
void uk_color(lv_obj_t *l, uint32_t color);
void uk_show(lv_obj_t *o, bool show);
// 数字和单位并排（底边对齐），例如「320 m」。返回容器，用 uk_numunit_set 改
lv_obj_t *uk_numunit(lv_obj_t *p, const lv_font_t *fnum, const lv_font_t *funit, uint32_t c, uint32_t cunit,
                     lv_align_t align, int x, int y);
void uk_numunit_set(lv_obj_t *nu, const char *num, const char *unit);
// 实心圆点 / 圆角块
lv_obj_t *uk_dot(lv_obj_t *p, int r, uint32_t c, lv_align_t align, int x, int y);
// 18×17 实心红心（预先算好的 A8 小图 + recolor，不用旋转，局部重画时不会缺角）
lv_obj_t *uk_heart(lv_obj_t *p, uint32_t c);
lv_obj_t *uk_box(lv_obj_t *p, int w, int h, int radius, uint32_t bg, uint32_t border, lv_align_t align, int x, int y);
void uk_bg(lv_obj_t *o, uint32_t c);
// 红色外圈 + 一行红字，告警用（未连接、数据中断）。msg 为 NULL 时隐藏
lv_obj_t *uk_alert(lv_obj_t *p, const lv_font_t *f, int y);
void uk_alert_set(lv_obj_t *a, const char *msg);

// ---- 圆弧（lv_arc）：半径 r 是外沿，宽 w，从 start 顺时针扫 sweep 度 ----
lv_obj_t *uk_arc(lv_obj_t *p, int r, int w, int start, int sweep, uint32_t bg, uint32_t fg);
void uk_arc_set(lv_obj_t *arc, int permille);    // 0..1000，从 start 开始填
void uk_arc_color(lv_obj_t *arc, uint32_t fg);

// ---- 刻度：n 格（n+1 根线），每 major_every 根一根长的。r 是外沿半径 ----
// red_from >= 0 时，从第 red_from 根起用 red 颜色（转速红区）
lv_obj_t *uk_ticks(lv_obj_t *p, int r, int start, int sweep, int n, int major_every,
                   int len, int len_major, int w, int w_major, uint32_t c, uint32_t c_major,
                   int red_from, uint32_t red);
// 沿圆周均匀摆 n 个文字（第 0 个在 start，最后一个在 start+sweep）
void uk_ring_labels(lv_obj_t *p, int r, int start, int sweep, const char *const *txt, int n,
                    const lv_font_t *f, uint32_t c);

// ---- 分段环：n 块，亮前 lit 块。colors 为 NULL 时亮块都用 on ----
lv_obj_t *uk_segs(lv_obj_t *p, int r, int w, int start, int sweep, int n, int gap_deg);
void uk_segs_set(lv_obj_t *s, int lit, const uint32_t *colors, uint32_t on, uint32_t off);

// ---- 导航箭头：画在一个 w×h 的框里，自动缩放居中 ----
typedef enum {
    UK_ARW_NONE,
    UK_ARW_TURN,      // 折向 deg（0 = 直行，负左正右）
    UK_ARW_UTURN,     // deg > 0 右掉头，其他值左掉头
    UK_ARW_ARRIVE,    // 同心圆靶心
    UK_ARW_PREVIEW,   // 远处预告：长白杆 + 灰色拐向
    UK_ARW_RING,      // 环岛，逆时针绕（右侧通行）：deg 是出口相对进环方向的转角（负左正右，±180 掉头），
                      // UK_RING_EXIT_ANY = 不知道出口
    UK_ARW_RING_CW,   // 环岛，顺时针绕（左侧通行），deg 同上
} uk_arw_t;
#define UK_RING_EXIT_ANY 999
lv_obj_t *uk_arrow(lv_obj_t *p, int w, int h, float line_k);   // line_k：线宽倍数，1 = 默认杆宽
void uk_arrow_set(lv_obj_t *a, uk_arw_t kind, int deg, uint32_t c, uint32_t c2);

typedef enum {
    UK_ARROW_CORNER,      // 现在不起作用：拐法固定照高德（保留给旧代码编译）
    UK_ARROW_ARC,
} uk_arrow_bend_t;

typedef enum {
    UK_ARROW_TRIANGLE,
    UK_ARROW_OPEN_V,
    UK_ARROW_PIXEL,
} uk_arrow_head_t;

// 从 uk_arrow_default_style 复制后按需覆盖。尺寸和比例均为有限非负值；
// 末段、头部取正值，arrive_ring/arrive_dot 在 [0, 1] 内。u_radius = 0：掉头半径自动（1.43 杆宽，头宽时放大）。
// 默认样式照高德转向图标：90° 直角折、45° 大圆弧、135° 小半径回勾、掉头圆顶（中心线半径 1.43 杆宽），
// 三角头宽 2.75、长 2.0 杆宽，各方向总高约 4.5～5 杆宽。bend 不再起作用，radius 是掉头半径的下限。
typedef struct {
    bool root;
    float root_k, arm_k;   // 根部、末段相对于默认路径的长度倍数
    uk_arrow_bend_t bend;
    float radius;         // 掉头圆顶中心线半径的下限（杆宽）
    bool round_cap;
    uk_arrow_head_t head;
    float head_width, head_length;   // 单位为杆宽
    float head_pen;       // OPEN_V 叉臂粗细，单位为杆宽；0 = 默认 0.62
    bool head_round;      // OPEN_V 叉臂外端画成圆头
    float u_radius, u_root, u_exit;    // 掉头：中心半径、入口和出口长度，单位为杆宽
    float arrive_ring, arrive_dot;    // 相对外半径的环宽、中心点半径
    float preview_root, preview_arm;  // 预告相对普通转向的根部、末段长度
    bool fit_each;        // true：每个形状各自缩放到框（换方向时杆宽会变）；默认 false：
                          // 直行、左右 45/90/135°、左右掉头按同一比例画，杆宽、圆弧、箭头头不变
    float outline;        // 描边宽（像素，缩放后），0 = 不描边。整个箭头先按外扩这么多画一遍 outline_color 垫底
    uint32_t outline_color;
} uk_arrow_style_t;

extern const uk_arrow_style_t uk_arrow_default_style;
// 按值拷贝；NULL 恢复默认样式。已设置的箭头会立即重建路径。
void uk_arrow_set_style(lv_obj_t *a, const uk_arrow_style_t *style);

// ---- 底图（main/dials/assets/，tools/gen_bg.sh 生成）----
// 整屏底图放在最底层，表盘其余对象建在它后面
lv_obj_t *uk_bgimg(lv_obj_t *p, const void *src);
// 遮盖弧：底图上预先画好整条渐变环，用这条弧从末端往回盖住「还没到」的部分。
// 显示进度 permille（0..1000），c 是环的底槽颜色
lv_obj_t *uk_cover(lv_obj_t *p, int r, int w, int start, int sweep, uint32_t c);
void uk_cover_set(lv_obj_t *a, int permille);

// ---- 数据 ----
// 把 nav_dir/nav_angle 换成箭头种类和角度
uk_arw_t uk_nav_arrow(const ride_state_t *s, int *deg);
// 方向的中文动作，例如「右转」「靠左行驶」
const char *uk_nav_action(const ride_state_t *s);
// 距离：数字和单位分开，例如 "247" + "m"、"1.9" + "km"
void uk_dist(int m, char *num, int n, const char **unit);
bool uk_speed_ok(const ride_state_t *s);       // 车速有效（蓝牙侧已把超时的来源标成 SPD_NONE）
bool uk_gps_ok(const ride_state_t *s);         // 手机 GPS（#SG：海拔、卫星数、HDOP、累计爬升）收到过且不超过 5 秒
int uk_speed(const ride_state_t *s);           // 四舍五入的整数 km/h

// 现在的时间（esp_timer 毫秒）。app.c 每次刷新前写，预览脚本直接设。
extern int64_t uk_now_ms;
// 显示「数据中断」：判断在 main/ride_state.h ride_nav_stale（手机 6 秒没消息，或 #SA 导航心跳 6 秒没来）
bool uk_nav_stale(const ride_state_t *s);
// 表盘要按时间动（逐字打出、闪烁）时设成截止时间，在那之前框架每 100ms 调一次 update
extern int64_t uk_anim_until;
void uk_anim_for(int ms);
// 把对象（连子对象）画进一块新的 RGB565 缓冲，失败返回 NULL。用完 lv_draw_buf_destroy（uk_snap.c，G15 跟手换表盘）
lv_draw_buf_t *uk_snap(lv_obj_t *o);

// ================= MotoNav 导航附加元素=================

// ---- 文字图片：手机渲染好的中文（'B' 图片栏，见 motonav.h）----
// 顶边 y、水平居中；超出半径 200 的圆就整体等比缩小。tint 是最亮处的亮度 0..255
lv_obj_t *uk_timg(lv_obj_t *p, int slot, int y, uint8_t tint);
// 栏变了才重新取图。返回这一栏有没有图
bool uk_timg_update(lv_obj_t *o, const ride_state_t *s);
void uk_timg_move(lv_obj_t *o, int y);

// ---- 车道：最多 8 条，推荐方向白色、其余暗灰，车道间虚线。宽 max_w、高 h 的框，水平居中，顶边 y ----
lv_obj_t *uk_lanes(lv_obj_t *p, int max_w, int h, int y);
void uk_lanes_set(lv_obj_t *o, const mn_lanes_t *l);

// ---- 限速牌：红圈白底黑字，下面一行距离。(x, y) 是圆心 ----
lv_obj_t *uk_limit(lv_obj_t *p, int x, int y);
void uk_limit_set(lv_obj_t *o, const ride_state_t *s, bool over);
// 有测速牌且车速超过限速
bool uk_over_speed(const ride_state_t *s);

// ---- 行程进度环（#e、#M）：没走的绿、走过的灰、当前位置白点；路况（#u）盖在没走的部分上 ----
lv_obj_t *uk_trip_ring(lv_obj_t *p, int r, int w);
void uk_trip_ring_set(lv_obj_t *o, const ride_state_t *s);
// 行程环该不该显示：返回已走比例 0..1000，不显示返回 -1
int uk_trip_permille(const ride_state_t *s);

// ---- 红绿灯小图标：竖着的灯箱 + 红黄绿三灯，高 h，(x, y) 是中心 ----
lv_obj_t *uk_light_icon(lv_obj_t *p, int h, int x, int y);
void uk_light_paint(lv_layer_t *L, float cx, float cy, float h);   // 直接画在层上（地图叠加 G5）

// ---- 电子眼图标（#c 图标 0–25）：0–15 相机，16–25 黄三角道路安全提示。高 h，(x, y) 是中心 ----
// 16 急弯 17 学校 18 事故多发 19 人行横道 20 陡坡 21 村庄 22 窄桥 23 落石 24 隧道 25 其他（G1，自己画的图形）
lv_obj_t *uk_cam_icon(lv_obj_t *p, int h, int x, int y);
void uk_cam_icon_set(lv_obj_t *o, int icon, int limit);
// 直接画在层上（地图叠加 G5 用）：中心 (cx, cy)、高 h。roundel 且 limit > 0 时相机换成红圈限速牌
void uk_cam_paint(lv_layer_t *L, float cx, float cy, float h, int icon, int limit, bool roundel);

// ---- 提示条（#y、#h）：重新规划最多 20 秒，更快路线最多 30 秒。没有返回 NULL ----
const char *uk_hint(const ride_state_t *s, uint32_t *color);
// 三个分页点：0 音乐、1 主表盘、2 天气
void uk_page_dots(lv_obj_t *p, int active);
// 行程行文字：到达时刻、剩余里程。eta 例 "19:25"，remain 例 "70.6km"
void uk_trip_text(const ride_state_t *s, char *eta, int ne, char *remain, int nr);

// ---- 电池图标（uk_batt.c）：所有表盘共用，别再自己用 uk_box 拼 ----
// style 选一个基本样式，可再或上 UK_BATT_POSTS（不画右侧正极帽，改成顶上两根极柱，像汽车蓄电池）
// 或 UK_BATT_LEFT（左右镜像：正极帽在左，电量从右往左长）：
//   UK_BATT_LINE    圆角线框 + 连续填充
//   UK_BATT_CELLS3  圆角线框 + 3 格；UK_BATT_CELLS4 = 4 格。没亮的格子画 dim
//   UK_BATT_PIXEL   像素风：直角切角外壳，整像素块连续填充，没有抗锯齿
// w×h 是整个图标（含正极帽/极柱）的外框，返回的容器就是这么大，调用方自己 lv_obj_align 摆位置。
// dim：分格样式没亮的格子、连续填充没填到的底色；传 UK_BATT_NO_DIM 就不画（空出来露底）。
enum { UK_BATT_LINE = 0, UK_BATT_CELLS3 = 1, UK_BATT_CELLS4 = 2, UK_BATT_PIXEL = 3, UK_BATT_POSTS = 0x10, UK_BATT_LEFT = 0x20 };
#define UK_BATT_NO_DIM 0xFF000000u
lv_obj_t *uk_batt(lv_obj_t *p, int style, int w, int h, uint32_t color, uint32_t dim);
// 电量 0–100；< 0 = 没数据：空壳（分格样式全画 dim），不画假电量
void uk_batt_set(lv_obj_t *b, int pct);
// 换颜色（电压异常变红之类）
void uk_batt_color(lv_obj_t *b, uint32_t color, uint32_t dim);
// 框里写电量数字代替填充（自行车表盘的样子：「72」），数字和外壳同色，没数据写「--」。
// 建好之后调一次；数字在外壳里面水平居中，字比框高时上下超出外壳内沿也照画（不裁）
void uk_batt_num(lv_obj_t *b, const lv_font_t *f);
// 12 V 铅酸电瓶电压 → 电量，按常用静置电压表：11.8 V 0%、12.0 25%、12.2 50%、12.4 75%、12.6 V 及以上 100%
// （发动机运转时充电电压 13–14.5 V 都算满）。ok = false（没接 OBD）返回 -1
int uk_batt_pct_12v(bool ok, float v);
