// 自行车 · 转向卡加地图。两套配色，点一下屏幕切换：0 = 白天（橙卡），1 = 夜间（深卡橙箭头、底部圆角深块橙读数）。
// 地图区：手机推来的底图和路线（uk_map.c，全彩帧 fmt 2 或四色底图兜底）画在转向卡和数据格之间的横带里，车头朝上，俯视。
// 两套配色的地图都是浅色地图：街区 #F6F2E6、道路白、绿地 #82D791、水面 #9ACAF6；
// 路线橙（白天 #FF8900、夜间 #FF9928）8 px 带近黑描边各 3 px，车后走过的照样用路线色；车标是蓝色导航箭头
// （白天 #1A5DCE 白边、夜间 #58A0FF 黑边）。比例尺按地图的每像素米数取整（1.2 m/px → 50 m、42 px），
// 右上角不画地图署名标签（仪表上不显示署名，2026-12-07 用户定）。
// 没有地图（手机没连、没位置、没帧也没四色底图）：地图对象隐藏，退回原来的浅色占位（中间「--」、标签「--」、比例尺「--」），逐像素同以前。
// 圆屏适配：绕表盘外沿一圈画区间环（bk_ring，本次骑行各区间时长占比，D47 用户意见）；
// 状态条下移 11 px 让开环，转向卡上沿跟着下移、卡里的内容上移 8 px，卡下沿不动。
#include "bike.h"
#include "app.h"
#include "shift_chip.h"
#include "sys.h"
#include "uk_map.h"
#include <string.h>

#define STATUS_END 44
#define CARD_DY    (-8)  // 卡里内容的上移量（卡变矮了 13 px）
#define CARD_END 214
#define MAP_END 373       // 底部数据格整体上抬 12 px（原先 385），夜间块底下放得下区间色线
#define CELL_DY (-12)
#define N_CELL_END 448    // 夜间深块下沿（含底部区间色线）
#define N_ZONE_LINE 6     // 夜间心率块底部区间色线的粗细
#define TURN_ORANGE 0xFF9000
#define MAP_BG 0xF4F2E8
#define MAP_TAG 0x161816
#define CELL_GREY 0x454B50   // 速度格的格名和单位

// 地图：横带 CARD_END..MAP_END，车在 (UK_C, CAR_Y)。
// 车标离横带下沿 18 px（箭头底边）
#define CAR_Y    332
#define MAP_MPX  1.2f     // 每像素米数：同其他地图表盘（四色底图和全彩帧都按它出）
#define C_BLOCK  0xF6F2E6
#define C_ROAD   0xFFFFFF
#define C_GREEN  0x82D791
#define C_WATER  0x9ACAF6

#define N_CARD 0x172120   // 夜间转向卡和底部数据块
#define N_GAP  0x081211   // 夜间状态栏和块间缝
#define N_FG2  0x889198   // 夜间格名和单位

typedef struct {
    uint32_t bg, fg, card, card_idle, arrow, cell, name, name_hr, num, chip_text;
    bool night;
} pal_t;

static const pal_t PAL[2] = {
    {BK_D_BG, BK_D_FG, TURN_ORANGE, MAP_BG, BK_D_FG, BK_D_BG, CELL_GREY, BK_D_FG, BK_D_FG, BK_D_BG, false},
    {N_GAP, 0xF4F6F6, N_CARD, N_CARD, BK_N_NUM, N_CARD, N_FG2, N_FG2, BK_N_NUM, 0x000000, true},
};

// 两套地图几何一样（视角号相同，换配色不用等手机出新帧），只差路线色
// 地图叠加（G5）：两套地图都是浅底。路线本身是橙色，路况的「缓行」改用深一点的金黄免得和路线混；限速牌在地图左侧
static const uk_map_ovl_t OVL = {{0xE0B000, 0xD84A10, 0x8E0E16}, {0x2DB84C, 0xF2B90C, 0xE5262A}, 0x9AA8B8, 3, 28, 20, 0x161206};
static const uk_map_hud_t HUD = {75, 262, 229, 6, 252, 0xFFFFFF, 0x161206, &font_mb_28};
static lv_obj_t *s_hud;
static const uk_map_style_t MAP[2] = {
    {0, CARD_END, UK_W, MAP_END - CARD_END, 0, UK_C, CAR_Y, MAP_MPX, {C_BLOCK, C_ROAD, C_GREEN, C_WATER}, C_BLOCK,
     0xFF8900, 0x161206, 0xFF8900, 8, 3, true, false, .ovl = &OVL},
    {0, CARD_END, UK_W, MAP_END - CARD_END, 0, UK_C, CAR_Y, MAP_MPX, {C_BLOCK, C_ROAD, C_GREEN, C_WATER}, C_BLOCK,
     0xFF9928, 0x050601, 0xFF9928, 8, 3, true, false, .ovl = &OVL},
};
// 车标：填充、描边（白天白边、夜间黑边）
static const uint32_t CAR_FILL[2] = {0x1A5DCE, 0x58A0FF}, CAR_EDGE[2] = {0xFFFFFF, 0x000000};

static int s_pal;
static lv_obj_t *s_root;
static lv_obj_t *s_map, *s_car, *s_map_none, *s_tag, *s_scale, *s_scale_sh, *s_bar, *s_bar_sh;
static int s_scale_m, s_scale_px;   // 有地图时的比例尺：多少米、多长
static DIAL_BSS ride_state_t s_last;
static lv_obj_t *s_clock, *s_card, *s_idle, *s_arrow, *s_dist, *s_action, *s_phone, *s_battery;
static lv_obj_t *s_road, *s_road_img, *s_speed, *s_hr_cell, *s_hr, *s_zone, *s_zone_text, *s_alert;
static bk_ring_t s_ring;

// 等比缩放到 231/256（约 90%），以左上角为轴。距离数字用：107 号缩到 69 px 字高
static lv_obj_t *scale90(lv_obj_t *o)
{
    lv_obj_set_style_transform_pivot_x(o, 0, 0);
    lv_obj_set_style_transform_pivot_y(o, 0, 0);
    lv_obj_set_style_transform_scale(o, 231, 0);
    return o;
}

static lv_obj_t *text(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_TOP_LEFT, x, y);
    lv_label_set_text(l, t);
    return l;
}

static lv_obj_t *s_chip;   // 换挡提示条（shift_chip.c）

// 车标：导航箭头（尖朝上、底边凹口），先画大一圈的描边色，再画填充。尖 (UK_C, CAR_Y - 32)，两翼底 y CAR_Y + 23
static void arrow4(lv_layer_t *L, uint32_t c, float cx, float top, float half, float bot, float notch)
{
    lv_draw_triangle_dsc_t t;
    lv_draw_triangle_dsc_init(&t);
    t.color = lv_color_hex(c);
    t.p[0] = (lv_point_precise_t){cx, top};
    t.p[1] = (lv_point_precise_t){cx - half, bot};
    t.p[2] = (lv_point_precise_t){cx, notch};
    lv_draw_triangle(L, &t);
    t.p[1] = (lv_point_precise_t){cx + half, bot};
    lv_draw_triangle(L, &t);
}

static void car_draw(lv_event_t *e)
{
    lv_layer_t *L = lv_event_get_layer(e);
    float cx = UK_C, y = CAR_Y;
    arrow4(L, CAR_EDGE[s_pal], cx, y - 36, 26.5f, y + 26, y + 15);
    arrow4(L, CAR_FILL[s_pal], cx, y - 31, 22.5f, y + 23, y + 11);
}

// 比例尺：取 20/50/100/200/500 米里画出来最接近 49 px 的一档
static void scale_pick(float m_px)
{
    static const int M[] = {20, 50, 100, 200, 500};
    int best = 0;
    for (int i = 1; i < (int)(sizeof M / sizeof M[0]); i++)
        if (fabsf(M[i] / m_px - 49) < fabsf(M[best] / m_px - 49)) best = i;
    s_scale_m = M[best];
    s_scale_px = (int)lroundf(M[best] / m_px);
}

static void create(lv_obj_t *p)
{
    const pal_t *P = &PAL[s_pal];
    s_root = p;
    uk_box(p, UK_W, UK_W, 0, P->bg, 0, LV_ALIGN_TOP_LEFT, 0, 0);

    s_clock = uk_label(p, &font_rcb_20, P->fg, LV_ALIGN_TOP_MID, -40, 21);
    s_phone = uk_dot(p, 4, BK_D_ERR, LV_ALIGN_TOP_MID, 0, 27);
    // 电量：公共电池图标（外壳 48×20 + 正极帽），框里只有数字
    s_battery = uk_batt(p, UK_BATT_LINE, 52, 20, P->fg, UK_BATT_NO_DIM);
    lv_obj_align(s_battery, LV_ALIGN_TOP_MID, 45, 19);
    uk_batt_num(s_battery, &font_rcb_20);

    // 夜间卡和地图之间留 3 px 深色缝
    s_card = uk_box(p, UK_W, CARD_END - STATUS_END - (P->night ? 3 : 0), P->night ? 6 : 0, P->card, 0,
                    LV_ALIGN_TOP_LEFT, 0, STATUS_END);
    s_arrow = uk_arrow(s_card, 68, 76, 0.7f);
    uk_arrow_style_t style = uk_arrow_default_style;
    // 大三角头。拐法用共用默认：头宽时共用画法自动放大圆弧半径，掉头放得下头
    style.head_width = 4.75f;
    style.head_length = 2.2f;
    uk_arrow_set_style(s_arrow, &style);
    lv_obj_align(s_arrow, LV_ALIGN_TOP_LEFT, 121, 55 + CARD_DY);
    s_dist = uk_numunit(s_card, &font_rc_107, &font_cnb_32, P->fg, P->fg,
                        LV_ALIGN_TOP_LEFT, 228, 41 + CARD_DY);
    scale90(s_dist);

    lv_obj_t *instruction = uk_box(s_card, 185, 30, 0, P->card, 0,
                                   LV_ALIGN_TOP_LEFT, 238, 123 + CARD_DY);
    s_action = uk_label(instruction, &font_cnb_20, P->fg, LV_ALIGN_LEFT_MID, 0, 0);
    s_road = uk_label(instruction, &font_cnb_20, P->fg, LV_ALIGN_LEFT_MID, 0, 0);
    lv_label_set_text(s_road, "--");
    // 路名：手机发来的文字图（'B' 栏 0，手机按 26 号粗体渲染），缩到和动作字一样高，超出框宽的截掉
    s_road_img = uk_timg(instruction, 0, 0, LV_OPA_COVER);
    lv_obj_set_style_image_recolor(s_road_img, lv_color_hex(P->fg), 0);

    s_idle = uk_label(s_card, &font_cnb_24, P->fg, LV_ALIGN_CENTER, 0, 0);

    // 地图区：底色（没有地图时就是占位），上面是手机推来的地图、车标，再上面是占位字、标签和比例尺
    uk_box(p, UK_W, MAP_END - CARD_END, 0, MAP_BG, 0, LV_ALIGN_TOP_LEFT, 0, CARD_END);
    s_map = uk_map(p, &MAP[s_pal]);
    s_car = lv_obj_create(p);
    lv_obj_remove_style_all(s_car);
    lv_obj_remove_flag(s_car, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(s_car, UK_C - 30, CAR_Y - 38);
    lv_obj_set_size(s_car, 61, 66);
    lv_obj_add_event_cb(s_car, car_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_flag(s_car, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *map = lv_obj_create(p);   // 透明的一层，和地图区同位置同大小，字和比例尺放在里面
    lv_obj_remove_style_all(map);
    lv_obj_remove_flag(map, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(map, UK_W, MAP_END - CARD_END);
    lv_obj_set_pos(map, 0, CARD_END);
    s_map_none = uk_label(map, &font_cnb_24, BK_D_FG2, LV_ALIGN_CENTER, 0, 0);
    lv_label_set_text(s_map_none, "--");
    // 夜间：地图标反过来是白底黑字，比例尺是白色
    s_tag = uk_box(map, 54, 27, 0, P->night ? 0xF4F6F5 : MAP_TAG, 0, LV_ALIGN_TOP_LEFT, 319, 11);
    lv_label_set_text(uk_label(s_tag, &font_cnb_14, P->night ? BK_D_FG : BK_D_BG, LV_ALIGN_CENTER, 0, 0), "--");
    uint32_t scale_c = P->night ? 0xFFFFFF : BK_D_FG;
    // 夜间白色比例尺压在浅色地图上，垫一圈灰（只在有地图时显示）
    scale_pick(MAP[s_pal].m_px);
    s_bar_sh = uk_box(map, s_scale_px + 2, 7, 0, 0x7B7B7B, 0, LV_ALIGN_TOP_LEFT, 86, 142);
    s_scale_sh = uk_label(map, &font_cnb_14, 0x7B7B7B, LV_ALIGN_TOP_LEFT, 89, 121);
    lv_label_set_text_fmt(s_scale_sh, "%d m", s_scale_m);
    lv_obj_add_flag(s_bar_sh, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_scale_sh, LV_OBJ_FLAG_HIDDEN);
    s_scale = uk_label(map, &font_cnb_14, scale_c, LV_ALIGN_TOP_LEFT, 88, 120);
    lv_label_set_text(s_scale, "--");
    s_bar = uk_box(map, 49, 5, 0, scale_c, 0, LV_ALIGN_TOP_LEFT, 87, 143);

    if (P->night) {
        // 夜间：两个圆角深块（画布 x 0–229、237–466），心率块底边是区间色
        uk_box(p, 229 + 6, N_CELL_END - MAP_END - 3, 6, P->cell, 0, LV_ALIGN_TOP_LEFT, -6, MAP_END + 3);
        s_hr_cell = uk_box(p, UK_W - 237 + 6, N_CELL_END - MAP_END - 3, 6, P->cell, 0, LV_ALIGN_TOP_LEFT, 237, MAP_END + 3);
        lv_obj_set_style_border_side(s_hr_cell, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(s_hr_cell, 0, 0);
    } else {
        s_hr_cell = uk_box(p, UK_C, UK_W - MAP_END, 0, BK_D_BG, 0, LV_ALIGN_TOP_LEFT, UK_C, MAP_END);
        uk_box(p, UK_W, 1, 0, BK_D_LINE, 0, LV_ALIGN_TOP_LEFT, 0, MAP_END);
        uk_box(p, 1, UK_W - MAP_END, 0, BK_D_LINE, 0, LV_ALIGN_TOP_LEFT, UK_C - 1, MAP_END);
    }
    text(p, &font_cn_20, P->name, 98, 391 + CELL_DY, "速度");   // 往里收让开区间环
    text(p, &font_cn_20, P->name, 172, 391 + CELL_DY, "km/h");
    text(p, &font_cn_20, P->name_hr, 240, 391 + CELL_DY, "心率");
    text(p, &font_cn_20, P->name_hr, 331, 391 + CELL_DY, "bpm");
    s_zone = uk_box(p, 28, 20, 4, BK_D_FG, 0, LV_ALIGN_TOP_LEFT, 290, 391 + CELL_DY);
    s_zone_text = uk_label(s_zone, &font_cnb_14, P->chip_text, LV_ALIGN_CENTER, 0, 0);
    s_speed = uk_label(p, &font_rc_40, P->num, LV_ALIGN_TOP_MID, -51, 417 + CELL_DY);
    s_hr = uk_label(p, &font_rc_40, P->num, LV_ALIGN_TOP_MID, 61, 417 + CELL_DY);
    bk_ring_create(&s_ring, p, P->night ? 0x2A323A : BK_D_LINE);
    s_alert = uk_alert(p, &font_cn_24, 235);
    s_chip = shift_chip_create(p, 10);
    s_hud = uk_map_hud(p, &HUD);
}

static void update(const ride_state_t *s)
{
    const pal_t *P = &PAL[s_pal];
    s_last = *s;
    shift_chip_update(s_chip, s);
    bk_ring_set(&s_ring, s);
    bool nav = s->phone_connected && s->nav_active;
    // 地图：画出来了就显示车标和真实比例尺，藏掉占位字和标签；没画就退回占位
    bool map = uk_map_update(s_map, s) != 0;
    uk_map_hud_set(s_hud, s);
    uk_show(s_car, map);
    uk_show(s_map_none, !map);
    uk_show(s_tag, !map);
    uk_show(s_scale_sh, map && P->night);
    uk_show(s_bar_sh, map && P->night);
    if (map) uk_text(s_scale, "%d m", s_scale_m);
    else uk_text(s_scale, "--");
    lv_obj_set_width(s_bar, map ? s_scale_px : 49);
    uk_bg(s_phone, s->phone_connected ? BK_D_OK : BK_D_ERR);
    struct tm now;
    if (sys_clock(&now)) uk_text(s_clock, "%d:%02d", now.tm_hour, now.tm_min);  // 如「14:32」，时不补零
    else uk_text(s_clock, "--:--");
    uk_batt_set(s_battery, s->sys_batt ? s->sys_batt_pct : -1);
    uk_bg(s_card, nav ? P->card : P->card_idle);
    uk_show(s_idle, !nav);
    uk_show(s_arrow, nav);
    uk_show(s_dist, nav);
    uk_show(lv_obj_get_parent(s_action), nav);
    if (nav) {
        int deg;
        uk_arw_t kind = uk_nav_arrow(s, &deg);
        uk_arrow_set(s_arrow, kind, deg, P->arrow, P->arrow);
        char num[12];
        const char *unit = "";
        if (s->nav_dist_m >= 0) uk_dist(s->nav_dist_m, num, sizeof num, &unit);
        else strcpy(num, "--");
        const lv_font_t *font = s->nav_dist_m < 10000 ? &font_rc_107
                              : s->nav_dist_m < 1000000 ? &font_rcb_64 : &font_rc_40;
        lv_obj_set_style_text_font(lv_obj_get_child(s_dist, 0), font, 0);
        lv_obj_set_style_pad_bottom(lv_obj_get_child(s_dist, 1),
                                    LV_MAX(0, font->base_line - font_cnb_32.base_line), 0);
        uk_numunit_set(s_dist, num, unit);
        uk_text(s_action, "%s", uk_nav_action(s));
        lv_obj_align_to(s_road, s_action, LV_ALIGN_OUT_RIGHT_MID, 7, 0);
        bool road = uk_timg_update(s_road_img, s);
        uk_show(s_road, !road);
        if (road) {
            lv_point_t sz;
            lv_text_get_size(&sz, uk_nav_action(s), &font_cnb_20, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            int h = lv_obj_get_style_height(s_road_img, 0);
            lv_image_set_pivot(s_road_img, 0, 0);
            lv_image_set_scale(s_road_img, BK_ROAD_SCALE);
            lv_obj_set_pos(s_road_img, sz.x + 7 - 2, (30 - h * BK_ROAD_SCALE / 256) / 2);   // 文字图左边带 2 px 透明边
        }
    } else {
        uk_text(s_idle, s->phone_connected ? "等待导航" : "手机未连接");
    }

    bk_kmh(s_speed, uk_speed_ok(s), s->speed_kmh);
    int zone = bk_zone(s->has_hr, s->hr_zone);
    if (P->night) {
        // 夜间：块底一道区间色线，区间号小标签是区间色底黑字
        lv_obj_set_style_border_width(s_hr_cell, zone ? N_ZONE_LINE : 0, 0);
        if (zone) lv_obj_set_style_border_color(s_hr_cell, lv_color_hex(bk_zone_rgb[zone]), 0);
        uk_bg(s_zone, zone ? bk_zone_rgb[zone] : P->cell);
    } else {
        uk_bg(s_hr_cell, zone ? bk_zone_rgb[zone] : BK_D_BG);
    }
    uk_text(s_hr, s->has_hr ? "%d" : "--", s->hr_bpm);
    uk_text(s_zone_text, zone ? "Z%d" : "--", zone);
    uk_alert_set(s_alert, uk_nav_stale(s) ? "数据中断" : NULL);
}

static void tap(int x, int y)
{
    (void)x;
    (void)y;
    s_pal ^= 1;
    lv_obj_t *p = s_root;
    lv_obj_clean(p);
    create(p);
    update(&s_last);
}

const dial_t dial_bike_turn = {"turn", create, update, NULL, tap, DIAL_MAIN, &s_pal, 2, .own_stale = true};
