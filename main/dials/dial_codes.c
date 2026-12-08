// 生成文件，别手改：python3 tools/gen_dial_codes.py（数据在 tools/dial_codes.json）
#include "dial_codes.h"
#include <stddef.h>

static const dial_code_t m0[] = {
    {"M01", "像素小人导航"},   // moto_pixel
    {"M14", "天气（侧页）"},   // moto_weather
    {"M02", "龙珠雷达导航"},   // moto_radar
    {"M07", "省电大箭头三段弧"},   // moto_eco
    {"M10", "蓝速度弧+绿电流弧"},   // moto_arcs
    {"M11", "橙色整圈刻度环"},   // moto_fullring
    {"M12", "骑行历史曲线"},   // moto_history
    {"M06", "线框地图+车道"},   // moto_wire
    {"M09", "电池总电压大字"},   // moto_bms
    {"M13", "电芯电压网格"},   // moto_cells
    {"M03", "小地图（11 种风格）"},   // moto_map
    {"M04", "暗色地图导航"},   // moto_darkmap
    {"M05", "浅色地图导航"},   // moto_lightmap
    {"M08", "深色 GPS 车速大字"},   // moto_gps
    {"M15", "音乐（侧页）"},   // moto_music
    {"M16", "环圈地图导航"},   // moto_ringmap
    {"M17", "科幻 HUD 车速+G 值"},   // moto_hud
    {"M18", "座舱地图大车速"},   // moto_cockpit
};
static const dial_code_t m1[] = {
    {"B01", "白天八格数据"},   // bike_grid
    {"B02", "夜间八格数据"},   // bike_cards
    {"B03", "转向卡+地图"},   // bike_turn
    {"B08", "本次骑行汇总"},   // bike_trip
    {"B05", "图形化字段"},   // bike_graph
    {"B06", "爬坡剖面"},   // bike_climb
    {"B07", "训练课程"},   // bike_workout
    {"B04", "赛段叠加地图"},   // bike_segment
    {"B09", "功率目标与体能余量"},   // bike_coach
};
static const dial_code_t m2[] = {
    {"C14", "黑盘转速刻度"},   // car_black
    {"C20", "法拉利白刻度车速"},   // car_needle
    {"C21", "白刻度车速+油量弧"},   // car_sweep
    {"C63", "液面（油量/车速）"},   // car_liquid
    {"C58", "上地图下诱导"},   // car_split
    {"C51", "红粗环海拔方位"},   // car_ring
    {"C60", "复古绿色 LCD"},   // car_lcd
    {"C28", "三圆环"},   // car_triring
    {"C01", "白盘大字车速"},   // car_white
    {"C15", "JDM 转子转速盘"},   // car_rotor
    {"C03", "超大粉色车速"},   // car_bigspeed
    {"C04", "极简车速+底部蓝弧"},   // car_minimal
    {"C05", "细橙环大字车速"},   // car_colorring
    {"C36", "极简指针时钟"},   // car_analog
    {"C08", "红色夜间点阵车速"},   // car_nightspeed
    {"C37", "蓝夜间指针时钟"},   // car_nightclock
    {"C38", "运动秒表指针时钟"},   // car_chrono
    {"C02", "白盘大字+转速副表"},   // car_subdial
    {"C22", "白色 0–6 刻度绿弧"},   // car_sixscale
    {"C29", "橙色粗弧"},   // car_orangearc
    {"C32", "电量进度环"},   // car_fuelring
    {"C43", "红夜间数字时钟"},   // car_digiclock
    {"C30", "蓝色粗弧车速"},   // car_bluearc
    {"C31", "绿色粗环"},   // car_thickgreen
    {"C23", "左右双刻度指针"},   // car_dualscale
    {"C40", "同心圆三彩点时钟"},   // car_dots
    {"C10", "电量格+大字车速"},   // car_bars
    {"C11", "大字车速+车门胎压警告"},   // car_warn
    {"C41", "方位刻度时钟"},   // car_compassclock
    {"C18", "白表面黄红区转速"},   // car_whiteface
    {"C19", "黑色密刻度指针"},   // car_dense
    {"C33", "白环彩虹弧"},   // car_rainbow
    {"C16", "深蓝渐变转速盘"},   // car_bluerpm
    {"C17", "经典指针转速盘"},   // car_pointer
    {"C34", "彩色分段环"},   // car_burst
    {"C39", "径向数字指针时钟"},   // car_radialclock
    {"C42", "无限环指针时钟"},   // car_infinity
    {"C07", "大字车速+限速牌"},   // car_limit
    {"C26", "斜刻度滚轮车速"},   // car_slant
    {"C12", "功率条+四角胎压"},   // car_powerbar
    {"C35", "LED 分段弧带"},   // car_led
    {"C24", "橙蓝填色扫过弧"},   // car_fill
    {"C06", "红色辉光车速"},   // car_glow
    {"C25", "宽刻度带车速"},   // car_band
    {"C65", "星空+蓝弧续航"},   // car_starry
    {"C61", "白底像素 BPM"},   // car_pixelbpm
    {"C66", "行星轨道"},   // car_planet
    {"C09", "方向盘+数码管车速"},   // car_wheel
    {"C67", "红色光锥剪影"},   // car_spotlight
    {"C54", "G 值准星"},   // car_gtarget
    {"C52", "红夜间罗盘"},   // car_compass
    {"C53", "车内温度罗盘"},   // car_cabin
    {"C47", "蓝夜间 P 档大字"},   // car_park
    {"C48", "P 档+四轮胎压"},   // car_ptires
    {"C68", "卡通贴图刻度弧"},   // car_sticker
    {"C13", "涂鸦 KM/H 大字"},   // car_graffiti
    {"C69", "红日 / 月夜"},   // car_sunmoon
    {"C27", "赛道斜刻度"},   // car_racetrack
    {"C46", "彩色波形圈时钟"},   // car_wave
    {"C55", "十字梯形 G 值"},   // car_gcross
    {"C70", "霓虹透视道路"},   // car_road
    {"C49", "彩色碎片 P 档"},   // car_confetti
    {"C56", "蓝色 G 值靶心"},   // car_gbullseye
    {"C57", "G 力同心虚线"},   // car_gforce
    {"C50", "车身俯视胎压"},   // car_tires
    {"C62", "像素夕阳"},   // car_pixelsunset
    {"C71", "整张插画皮肤"},   // car_skin
    {"C64", "橙蓝撞色色块"},   // car_camo
    {"C44", "数字时钟+频谱柱"},   // car_spectrum
    {"C45", "数字时钟+横波形"},   // car_waveclock
    {"C59", "2.5D 路口导航"},   // car_junction
    {"C72", "座舱地图大车速"},   // car_cockpit
};
// M01、M02、M03、M04、M05、M06、M07、M08、M09、M10、M11、M12、M13、M16、M17、M18
static const unsigned char o0[] = {0, 2, 10, 11, 12, 7, 3, 13, 8, 4, 5, 6, 9, 15, 16, 17};
// 左右滑：M01、M14、M02、M03、M04、M05、M06、M07、M08、M09、M10、M11、M12、M13、M16、M17、M18、M15
static const unsigned char r0[] = {0, 1, 2, 10, 11, 12, 7, 3, 13, 8, 4, 5, 6, 9, 15, 16, 17, 14};
// B01、B02、B03、B04、B05、B06、B07、B08、B09
static const unsigned char o1[] = {0, 1, 2, 7, 4, 5, 6, 3, 8};
// 左右滑：B01、B02、B03、B04、B05、B06、B07、B08、B09
static const unsigned char r1[] = {0, 1, 2, 7, 4, 5, 6, 3, 8};
// C01、C02、C03、C04、C05、C06、C07、C08、C09、C10、C11、C12、C13、C14、C15、C16、C17、C18、C19、C20、C21、C22、C23、C24、C25、C26、C27、C28、C29、C30、C31、C32、C33、C34、C35、C36、C37、C38、C39、C40、C41、C42、C43、C44、C45、C46、C47、C48、C49、C50、C51、C52、C53、C54、C55、C56、C57、C59、C60、C61、C62、C63、C64、C65、C66、C67、C68、C69、C70、C71、C72
static const unsigned char o2[] = {8, 17, 10, 11, 12, 42, 37, 14, 47, 26, 27, 39, 55, 0, 9, 32, 33, 29, 30, 1, 2, 18, 24, 41, 43, 38, 57, 7, 19, 22, 23, 20, 31, 34, 40, 13, 15, 16, 35, 25, 28, 36, 21, 68, 69, 58, 52, 53, 61, 64, 5, 50, 51, 49, 59, 62, 63, 70, 6, 45, 65, 3, 67, 44, 46, 48, 54, 56, 60, 66, 71};
// 左右滑：C01、C02、C03、C04、C05、C06、C07、C08、C09、C10、C11、C12、C13、C14、C15、C16、C17、C18、C19、C20、C21、C22、C23、C24、C25、C26、C27、C28、C29、C30、C31、C32、C33、C34、C35、C36、C37、C38、C39、C40、C41、C42、C43、C44、C45、C46、C47、C48、C49、C50、C51、C52、C53、C54、C55、C56、C57、C59、C60、C61、C62、C63、C64、C65、C66、C67、C68、C69、C70、C71、C72
static const unsigned char r2[] = {8, 17, 10, 11, 12, 42, 37, 14, 47, 26, 27, 39, 55, 0, 9, 32, 33, 29, 30, 1, 2, 18, 24, 41, 43, 38, 57, 7, 19, 22, 23, 20, 31, 34, 40, 13, 15, 16, 35, 25, 28, 36, 21, 68, 69, 58, 52, 53, 61, 64, 5, 50, 51, 49, 59, 62, 63, 70, 6, 45, 65, 3, 67, 44, 46, 48, 54, 56, 60, 66, 71};
// Beta：M10 电池 BMS 数据（电流、电压、压差）、M11 电池 BMS 数据（压差、电流、电压）、M12 电池 BMS 数据（电流、压差曲线）、M09 电池 BMS 数据（总电压、电流、压差、循环）、M13 电池 BMS 数据（单体电压、温度）
static const unsigned char b0[] = {0, 0, 0, 0, 1, 1, 1, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0};
// Beta：B07 训练课程（目标、步骤、进度）
static const unsigned char b1[] = {0, 0, 0, 0, 0, 0, 1, 0, 0};
// Beta：C29 车灯状态、C23 电机功率（电车）、C10 四轮胎压、C11 四轮胎压、车门状态、C18 四轮胎压、C19 四轮胎压、C17 电机功率、驾驶模式、C34 电机功率、驾驶模式、C07 盲区提示、C26 四轮胎压、C12 四轮胎压、电机功率、C24 内圈蓝弧没有对应数据、C06 车灯状态、C70 转速盘红弧不跟转速、C57 电机功率、C50 四轮胎压、电池温度
static const unsigned char b2[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 1, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 1, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0};
// 分类：像素风 M01；地图导航 M02、M03、M04、M05、M06、M07、M16、M18；车速大字 M08、M09、M17；刻度弧环 M10、M11；数据图表 M12、M13
static const char *const gn0[] = {"像素风", "地图导航", "车速大字", "刻度弧环", "数据图表"};
static const unsigned char gs0[] = {0, 1, 9, 12, 14, 16};
static const unsigned char gd0[] = {0, 2, 10, 11, 12, 7, 3, 15, 17, 13, 8, 16, 4, 5, 6, 9};
// 分类：数据格 B01、B02；地图导航 B03、B04；图表训练 B05、B06、B07、B09；骑行汇总 B08
static const char *const gn1[] = {"数据格", "地图导航", "图表训练", "骑行汇总"};
static const unsigned char gs1[] = {0, 2, 4, 8, 9};
static const unsigned char gd1[] = {0, 1, 2, 7, 4, 5, 6, 8, 3};
// 分类：车速大字 C01、C02、C03、C04、C05、C06、C07、C08、C09、C10、C11、C12、C13；指针刻度盘 C14、C15、C16、C17、C18、C19、C20、C21、C22、C23、C24、C25、C26、C27；彩色弧环 C28、C29、C30、C31、C32、C33、C34、C35；时钟 C36、C37、C38、C39、C40、C41、C42、C43、C44、C45、C46；档位与胎压 C47、C48、C49、C50；罗盘 C51、C52、C53；G 值 C54、C55、C56、C57；导航地图 C59、C72；像素风 C60、C61、C62；插画 C63、C64、C65、C66、C67、C68、C69、C70、C71
static const char *const gn2[] = {"车速大字", "指针刻度盘", "彩色弧环", "时钟", "档位与胎压", "罗盘", "G 值", "导航地图", "像素风", "插画"};
static const unsigned char gs2[] = {0, 13, 27, 35, 46, 50, 53, 57, 59, 62, 71};
static const unsigned char gd2[] = {8, 17, 10, 11, 12, 42, 37, 14, 47, 26, 27, 39, 55, 0, 9, 32, 33, 29, 30, 1, 2, 18, 24, 41, 43, 38, 57, 7, 19, 22, 23, 20, 31, 34, 40, 13, 15, 16, 35, 25, 28, 36, 21, 68, 69, 58, 52, 53, 61, 64, 5, 50, 51, 49, 59, 62, 63, 70, 71, 6, 45, 65, 3, 67, 44, 46, 48, 54, 56, 60, 66};

static const struct {
    const dial_code_t *t; int n; const unsigned char *o; int on; const unsigned char *r; int rn;
    const char *const *gn; int gc; const unsigned char *gs; const unsigned char *gd; const unsigned char *b;
} s_modes[] = {
    {m0, 18, o0, 16, r0, 18, gn0, 5, gs0, gd0, b0},
    {m1, 9, o1, 9, r1, 9, gn1, 4, gs1, gd1, b1},
    {m2, 72, o2, 71, r2, 71, gn2, 10, gs2, gd2, b2},
};

static int mode_ok(int mode) { return mode >= 0 && mode < (int)(sizeof s_modes / sizeof s_modes[0]); }

int dial_main_count(int mode) { return mode_ok(mode) ? s_modes[mode].on : 0; }

int dial_main_at(int mode, int pos)
{
    if (!mode_ok(mode) || pos < 0 || pos >= s_modes[mode].on) return -1;
    return s_modes[mode].o[pos];
}

int dial_main_pos(int mode, int dial)
{
    if (!mode_ok(mode)) return -1;
    for (int i = 0; i < s_modes[mode].on; i++)
        if (s_modes[mode].o[i] == dial) return i;
    return -1;
}

int dial_ring_step(int mode, int dial, int dir)
{
    if (!mode_ok(mode)) return -1;
    int n = s_modes[mode].rn;
    for (int i = 0; i < n; i++)
        if (s_modes[mode].r[i] == dial) return s_modes[mode].r[((i + (dir < 0 ? -1 : 1)) % n + n) % n];
    return -1;
}

int dial_ring_count(int mode) { return mode_ok(mode) ? s_modes[mode].rn : 0; }

int dial_ring_at(int mode, int pos)
{
    if (!mode_ok(mode) || pos < 0 || pos >= s_modes[mode].rn) return -1;
    return s_modes[mode].r[pos];
}

int dial_beta(int mode, int dial)
{
    return mode_ok(mode) && dial >= 0 && dial < s_modes[mode].n ? s_modes[mode].b[dial] : 0;
}

int dial_group_count(int mode) { return mode_ok(mode) ? s_modes[mode].gc : 0; }

const char *dial_group_name(int mode, int g)
{
    return mode_ok(mode) && g >= 0 && g < s_modes[mode].gc ? s_modes[mode].gn[g] : NULL;
}

int dial_group_size(int mode, int g)
{
    if (!mode_ok(mode) || g < 0 || g >= s_modes[mode].gc) return 0;
    return s_modes[mode].gs[g + 1] - s_modes[mode].gs[g];
}

int dial_group_at(int mode, int g, int i)
{
    if (i < 0 || i >= dial_group_size(mode, g)) return -1;
    return s_modes[mode].gd[s_modes[mode].gs[g] + i];
}

const dial_code_t *dial_code_get(int mode, int dial)
{
    if (mode < 0 || mode >= (int)(sizeof s_modes / sizeof s_modes[0])) return NULL;
    if (dial < 0 || dial >= s_modes[mode].n) return NULL;
    return &s_modes[mode].t[dial];
}
