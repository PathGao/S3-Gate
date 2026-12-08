#pragma once
// 地图表盘共用：把手机推来的底图（'M' type 3，四类颜色；type 5 全彩帧）和路线（type 2）按 #p 的位置和朝向画出来，
// 车头朝上（地图跟着朝向转）。没有位置、底图和路线都对不上坐标系时对象隐藏，表盘照旧显示它自己的底色。
// 底图按像素直接写进 LVGL 的帧缓冲（不占额外内存），每次重画只算这次要刷新的那块；路线用 lv_draw_line。
// 数据在 ride_state.c（ride_map_lock），内存和性能见 docs/operation-logic.md「地图」。
#include "uk.h"

struct uk_map_px;

// 地图叠加（G5、G8、G16，docs/operation-logic.md 10.13）：表盘按自己的配色启用（uk_map_style_t.ovl），NULL = 不画。
// 叠加跟着地图转和平移；图标本身始终正着。没有对应数据时一个像素也不画，画面和不启用一样。
//   原路线（'M' type 4）：淡色细线，在路线下面
//   路况（#u）：前方路线上不畅通的那几段改涂路况色；弯急（#Q 开时）：前方路线整段按弯急涂色，盖过路况色
//   红绿灯（type 2 路线里带的）：前方路线上的小灯箱
//   电子眼、安全提示（#c）：路上一个小圆点，图标牌放在旁边；几个挨在一起时往上叠、换边，不互相盖、不盖车标
// 清爽模式（#w）叠加全不画（原路线、路况、弯急、红绿灯、电子眼）；巡航（#z）没有路线，只画电子眼
typedef struct {
    uint32_t traf[3];         // 路况：缓行、拥堵、严重拥堵
    uint32_t curv[3];         // 弯急：缓、中、急
    uint32_t ghost;           // 原路线
    uint8_t ghost_w;          // 原路线线宽
    uint8_t icon;             // 电子眼牌、安全提示三角的高（像素）
    uint8_t light_h;          // 红绿灯灯箱高（像素）
    uint32_t pin;             // 电子眼在路上的小圆点和牵引线
} uk_map_ovl_t;
// 两套常用配色：浅底路况用黄橙深红，深底提亮一档；弯急都是绿黄红。g 原路线色，pin 电子眼小圆点
#define UK_OVL_LIGHT(g, pin) {{0xF2B90C, 0xE8601C, 0xA3141C}, {0x2DB84C, 0xF2B90C, 0xE5262A}, g, 3, 30, 22, pin}
#define UK_OVL_DARK(g, pin)  {{0xFFD23C, 0xFF7A2E, 0xFF3B3B}, {0x48E070, 0xFFD23C, 0xFF4545}, g, 3, 30, 22, pin}

typedef struct {
    int x, y, w, h;           // 地图区（画布坐标）
    int clip_r;               // > 0：只画屏幕中心半径 clip_r 的圆内（圆外透出下面）
    int car_x, car_y;         // 本车在画布上的位置（车标由表盘自己画）
    float m_px;               // 屏幕上每像素多少米
    uint32_t col[4];          // 0 街区 1 道路 2 绿地 3 水面
    uint32_t off;             // 底图没覆盖到的地方
    uint32_t route;           // 还没走的路线
    uint32_t edge;            // 路线描边（edge_w > 0 才画）
    uint32_t passed;          // 走过的路线（show_passed 才画）
    uint8_t route_w, edge_w;  // 路线宽、描边每边多宽
    bool show_passed;
    bool dest;                // 终点画一个圆点（路线色，白边）
    uint8_t passed_w;         // 走过的路线宽，0 = 同 route_w（不画描边）
    uint8_t block;            // 像素风：3 = 底图按 3×3 屏幕像素一个大像素画（取格子中心最近的图片像素，不混色）；0、1 = 正常
    // 全彩帧（fmt 2，每像素一个语义类别）的楼块颜色：楼顶、背光楼侧（向光面和中间那层由街区色往它混一半、四分之三）。
    // 0 = 这个表盘没有楼块（手机也不会发楼块类别），按街区色。其余类别的颜色从上面的四色、路线色来（uk_map.c fc_pal）
    uint32_t bld_roof, bld_side;
    // 像素风标识（A13）：不为 NULL 时，底图写完、还在层缓冲上就回调它，表盘把路线、车标这些按 block 格子直接写进
    // 地图像素（uk_map_px_cell）。设了它，四色底图时 uk_map 自己不画路线和终点（交给回调）；全彩帧的路线手机已画在图上
    void (*mark)(const struct uk_map_px *p);
    const uk_map_ovl_t *ovl;  // 地图叠加（G5、G8、G16），NULL = 不画（像素风 mark 表盘自己画，不用这个）
} uk_map_style_t;

// 回调参数。坐标是画布坐标（和 car_x、car_y 同一套）；格子 (c, r) 是 [x + c·B, x + c·B + B) × [y + r·B, y + r·B + B)，
// B = block（≤ 1 时按 1）
typedef struct uk_map_px {
    float cx, cy, hdg;        // 本车（米）和朝向（度），平滑过的，和底图同一个
    int block;
    bool fc;                  // 这次画的是全彩帧（路线手机已画在图上）
    bool route;               // 这次该画路线：导航中、路线和坐标系对得上（mp->route 能用）
    const mn_map_t *mp;       // 地图数据，回调期间持锁
    int c0, r0, c1, r1;       // 这一块要画的格子范围（含两端），范围外的写了也会被裁掉
    const void *priv;
} uk_map_px_t;
// 一个格子涂成 color（0xRRGGBB）：裁到这一块、圆内（clip_r）
void uk_map_px_cell(const uk_map_px_t *p, int c, int r, uint32_t color);
// 地图现在画的本车位置（米）和朝向（度），平滑过的。地图没画时返回 false
bool uk_map_pose(lv_obj_t *m, float *x, float *y, float *hdg);

enum { UK_MAP_BASE = 1, UK_MAP_ROUTE = 2 };

// 地图订阅（G,MS）：app.c 建表盘前调 begin，建完调 end；这中间没建地图对象就报 G,MS,0（不是地图表盘）。
// 旧表盘删掉、进菜单都不报，地图表盘换地图表盘只报一条新样式
void uk_map_dial_begin(void);
void uk_map_dial_end(void);

// st 要一直有效（表盘里的 static const）
lv_obj_t *uk_map(lv_obj_t *p, const uk_map_style_t *st);
void uk_map_set_style(lv_obj_t *m, const uk_map_style_t *st);
// 位置、底图、路线变了就重画。返回这次画了什么（UK_MAP_BASE | UK_MAP_ROUTE），0 = 什么也没画（对象隐藏）。
// 路线只在导航中画。位置和朝向是平滑过的（motonav.h mn_pose_t）：行驶中会用 uk_anim_for 让框架每 100 ms 调一次
int uk_map_update(lv_obj_t *m, const ride_state_t *s);
// 地图现在画的朝向（度，0–360，平滑过的）。地图没画时返回 raw（#p 原值）。随朝向转的指北针、罗盘圈用它，才和地图一致
float uk_map_hdg(lv_obj_t *m, float raw);
// 导航常见的本车标记：白边圆盘 + 白色箭头（朝上），圆心 (x, y)、半径 r。地图没画时表盘自己隐藏它
lv_obj_t *uk_map_car(lv_obj_t *p, int x, int y, int r, uint32_t fill);

// ---- 地图表盘的抬头元素（G5、G6、G14）：限速牌、超速红圈、巡航标签 ----
// 限速牌（uk_limit）在 (lim_x, lim_y)；超速时屏幕外圈一道红环（半径 ring_r、宽 ring_w）；巡航（#z）时在 tag_y 显示
// 「巡航」小胶囊，导航中高德建议换路时同一个位置换成绿底「更快路线 省 N 分钟」（30 秒）。特效（fx.c）期间全藏。清爽模式（#w）限速牌和红环都不显示
typedef struct {
    int lim_x, lim_y;
    int ring_r, ring_w;
    int tag_y;
    uint32_t tag_fg, tag_bg;
    // 限速牌的数字字体：NULL = 像素风的 uk_limit（距离灰字）；给了就画圆头无衬线的牌子（两位数用它，三位数用
    // font_mb_20），距离放在牌子下面一个 tag_bg 底、tag_fg 字的小胶囊里，在什么底图上都看得清
    const lv_font_t *font;
} uk_map_hud_t;
// h 要一直有效（表盘里的 static const）
lv_obj_t *uk_map_hud(lv_obj_t *p, const uk_map_hud_t *h);
void uk_map_hud_set(lv_obj_t *o, const ride_state_t *s);

