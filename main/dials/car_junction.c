// 汽车 · 路口导航：上部深蓝路口图，顶部路名；下部深色面板里
// 左边转向箭头，右边动作、大号距离和一行剩余里程 / 到达时刻。
// 距离上面那行是「转向动作」（左转、右转…），下面那行是「剩余里程 到达时刻」，路名用手机发来的路名图。
// 地图：手机推来的底图和路线（uk_map.c）画在上部，车头朝上；路线是白色粗线，本车是白色三角。
// 没有底图时地图区是深蓝底色。
// 导航数据来自手机（MotoNav 协议）；没在导航时箭头不画，距离和两行字显示「--」。
// 四套配色，点一下屏幕依次切换：0 = 本表盘原来的深蓝；1–3 = 原 C58 上地图下诱导（car_split.c）的浅蓝、深蓝夜间、暗底，
// 版式都照本表盘，只换颜色（取自 car_split.c 的 PAL、MAP）。
// C58 的深蓝夜间是紫蓝地图（#372E68）配琥珀路线，和本表盘的深蓝（#5E6DC6、白路线）差得远，没有合并。
// 地图几何（地图区、车位、比例、路线粗细）四套一样，换配色不用等手机出新帧，全彩帧的 16 色由 mapfc_cls_pal 按各套的四色和路线色配。
#include <math.h>
#include <string.h>
#include "uk.h"
#include "uk_map.h"
#include "app.h"

enum { MAP_H = 324, CAR_Y = 262 };   // 地图和面板的分界、车的位置
enum { NPAL = 4 };

typedef struct {
    uint32_t map;              // 地图区底色（没有底图时）
    uint32_t panel, panel2;    // 下部面板，往下渐变到 panel2
    uint32_t text, sub;        // 动作、距离；下面那行小字
    uint32_t car, car_edge;    // 本车三角：填充、描边
    uint32_t dark;             // 路名白字下面那层深色字：这套配色里最深的颜色
} pal_t;

static const pal_t PAL[NPAL] = {
    // 0：深蓝。最深的是路线描边 #2B3A8C
    {0x5E6DC6, 0x55586F, 0x51546B, 0xFFFFFF, 0xF0F0F4, 0xFFFFFF, 0x2B3A8C, 0x2B3A8C},
    // 1：C58 浅蓝：浅蓝地图、近黑诱导区、灰白字。最深的是诱导区 #12181D
    {0xAFBEDF, 0x12181D, 0x0F1418, 0xC8CCD7, 0x969AA1, 0xFFFFFF, 0x1A3F9A, 0x12181D},
    // 2：C58 深蓝夜间：紫蓝地图、灰紫诱导区、琥珀路线。最深的是路线描边 #1F1A40
    {0x372E68, 0x302838, 0x2C2434, 0xC4CCF4, 0x9C9CC0, 0xD8E0F0, 0x1F1A40, 0x1F1A40},
    // 3：C58 暗底：地图和诱导区同一块暗灰。最深的是路线描边 #22303E
    {0x434C58, 0x434C58, 0x3F4854, 0xE6ECF6, 0xB0B8C4, 0xE4E8F0, 0x22303E, 0x22303E},
};

// 车在 (233, 262)，每像素 1.2 米：车到圆边最远约 314 m。路线 11 宽、描边各 2，四套一样（几何同，帧通用）
// 地图叠加（G5）：01 中蓝、02 浅底，03 04 深底；限速牌在地图左侧，巡航标签在车标和面板之间
static const uk_map_ovl_t OVL_S[NPAL] = {UK_OVL_DARK(0x7C88CC, 0xFFFFFF), UK_OVL_LIGHT(0x8E9CBE, 0x1A1F26),
                                         UK_OVL_DARK(0x5A5090, 0xF2F2F2), UK_OVL_DARK(0x6A7480, 0xF2F2F2)};
static const uk_map_hud_t HUD[NPAL] = {
    {108, 200, 229, 6, 300, 0xFFFFFF, 0x2B3A8C, &font_mb_28},
    {108, 200, 229, 6, 300, 0xFFFFFF, 0x1A3F9A, &font_mb_28},
    {108, 200, 229, 6, 300, 0xFFFFFF, 0x1F1A40, &font_mb_28},
    {108, 200, 229, 6, 300, 0xFFFFFF, 0x22303E, &font_mb_28},
};
static lv_obj_t *s_hud;
static const uk_map_style_t MAP[NPAL] = {
    {0, 0, UK_W, MAP_H, 0, UK_C, CAR_Y, 1.2f, {0x5E6DC6, 0x8692DC, 0x5672BC, 0x4A5AB8}, 0x5E6DC6, 0xFFFFFF, 0x2B3A8C, 0, 11, 2, false, false, .ovl = &OVL_S[0]},
    {0, 0, UK_W, MAP_H, 0, UK_C, CAR_Y, 1.2f, {0xAFBEDF, 0xF4F6FB, 0x9CCB9E, 0x7FA4DA}, 0xAFBEDF, 0x2F6FE8, 0x1A3F9A, 0, 11, 2, false, false, .ovl = &OVL_S[1]},
    {0, 0, UK_W, MAP_H, 0, UK_C, CAR_Y, 1.2f, {0x372E68, 0x54489A, 0x2F4A5E, 0x2A2A80}, 0x372E68, 0xF5B52E, 0x1F1A40, 0, 11, 2, false, false, .ovl = &OVL_S[2]},
    {0, 0, UK_W, MAP_H, 0, UK_C, CAR_Y, 1.2f, {0x434C58, 0x66717F, 0x3C5148, 0x34465E}, 0x434C58, 0x3DA5FF, 0x22303E, 0, 11, 2, false, false, .ovl = &OVL_S[3]},
};

// 顶部路名：手机发来的白字图（第 0 栏，透明底 A8），图顶 y=50。下面先垫 8 份同一张图、染成这套配色最深的颜色，
// 上下左右各偏 2 px、斜向各偏 1 px，等于一圈约 2 px 的深色描边（car_black.c 小标签同一做法，那里偏 1 px）。
// 地图和路线在它们之前建，所以路线从字后面穿过，压不到字
enum { ROAD_Y = 50, SH_N = 8 };
static const int8_t SH_D[SH_N][2] = {{-2, 0}, {2, 0}, {0, -2}, {0, 2}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1}};

static int s_pal;
static lv_obj_t *s_root, *s_map, *s_car;
static DIAL_BSS ride_state_t s_last;

// 本车：实心三角，深色描边，尖朝上
static void car_draw(lv_event_t *e)
{
    const pal_t *P = &PAL[s_pal];
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color = lv_color_hex(P->car_edge);
    d.p[0] = (lv_point_precise_t){a.x1 + 14, a.y1};
    d.p[1] = (lv_point_precise_t){a.x1 + 28, a.y1 + 30};
    d.p[2] = (lv_point_precise_t){a.x1, a.y1 + 30};
    lv_draw_triangle(lv_event_get_layer(e), &d);
    d.color = lv_color_hex(P->car);
    d.p[0] = (lv_point_precise_t){a.x1 + 14, a.y1 + 5};
    d.p[1] = (lv_point_precise_t){a.x1 + 24, a.y1 + 27};
    d.p[2] = (lv_point_precise_t){a.x1 + 4, a.y1 + 27};
    lv_draw_triangle(lv_event_get_layer(e), &d);
}

static lv_obj_t *s_sh[SH_N], *s_road, *s_arrow, *s_act, *s_num, *s_unit, *s_trip;
static int s_road_seq;
static lv_font_t s_fnum;    // Montserrat Bold 70 只有数字和 -，小数点退到 mb_56

static void create(lv_obj_t *p)
{
    const pal_t *P = &PAL[s_pal];
    s_root = p;
    uk_box(p, UK_W, MAP_H, 0, P->map, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    s_map = uk_map(p, &MAP[s_pal]);
    s_car = lv_obj_create(p);
    lv_obj_remove_style_all(s_car);
    lv_obj_remove_flag(s_car, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_car, 29, 31);
    lv_obj_set_pos(s_car, UK_C - 14, CAR_Y - 17);
    lv_obj_add_event_cb(s_car, car_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_t *pn = uk_box(p, UK_W, UK_W - MAP_H, 0, P->panel, 0, LV_ALIGN_TOP_LEFT, 0, MAP_H);
    lv_obj_set_style_bg_grad_color(pn, lv_color_hex(P->panel2), 0);
    lv_obj_set_style_bg_grad_dir(pn, LV_GRAD_DIR_VER, 0);

    for (int i = 0; i < SH_N; i++) {
        s_sh[i] = lv_image_create(p);
        lv_obj_remove_flag(s_sh[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_image_recolor(s_sh[i], lv_color_hex(P->dark), 0);
        lv_obj_set_style_image_recolor_opa(s_sh[i], LV_OPA_COVER, 0);
        lv_obj_add_flag(s_sh[i], LV_OBJ_FLAG_HIDDEN);
    }
    s_road_seq = -1;
    s_road = uk_timg(p, 0, ROAD_Y, 255);

    s_arrow = uk_arrow(p, 52, 90, 1.25f);
    lv_obj_align(s_arrow, LV_ALIGN_TOP_LEFT, 79, 322);
    uk_arrow_style_t st = uk_arrow_default_style;
    st.head_width = 2.6f;
    st.head_length = 1.5f;
    uk_arrow_set_style(s_arrow, &st);

    s_act = uk_label(p, &font_cnb_32, P->text, LV_ALIGN_TOP_MID, 8, 322);
    s_fnum = font_mb_70;
    s_fnum.fallback = &font_mb_56;
    s_num = uk_label(p, &s_fnum, P->text, LV_ALIGN_TOP_LEFT, 0, 0);
    s_unit = uk_label(p, &font_mb_20, P->text, LV_ALIGN_TOP_LEFT, 0, 0);
    s_trip = uk_label(p, &font_cnb_20, P->sub, LV_ALIGN_TOP_MID, 4, 436);
    s_hud = uk_map_hud(p, &HUD[s_pal]);
}

// 深色那 8 份跟着路名图走：同一张图（uk_timg 换图时先清再设，这里也一样）、同样的大小、缩放和缩放中心，位置各偏一点。
// 位置、大小取样式里设的值（坐标要等下一次布局才更新）
static void road_shadow(const ride_state_t *s)
{
    bool road = !lv_obj_has_flag(s_road, LV_OBJ_FLAG_HIDDEN) && lv_image_get_src(s_road);
    bool fresh = s_road_seq != s->img_seq[0];
    s_road_seq = s->img_seq[0];
    lv_point_t pv;
    lv_image_get_pivot(s_road, &pv);
    for (int i = 0; i < SH_N; i++) {
        lv_obj_t *o = s_sh[i];
        if (fresh) lv_image_set_src(o, NULL);
        if (road) {
            if (fresh) lv_image_set_src(o, lv_image_get_src(s_road));
            lv_obj_set_size(o, lv_obj_get_style_width(s_road, 0), lv_obj_get_style_height(s_road, 0));
            lv_image_set_pivot(o, pv.x, pv.y);
            lv_image_set_scale(o, lv_image_get_scale(s_road));
            lv_obj_set_pos(o, lv_obj_get_style_x(s_road, 0) + SH_D[i][0], lv_obj_get_style_y(s_road, 0) + SH_D[i][1]);
        }
        uk_show(o, road);
    }
}

static void update(const ride_state_t *s)
{
    const pal_t *P = &PAL[s_pal];
    s_last = *s;
    bool nav = s->nav_active;
    uk_show(s_car, uk_map_update(s_map, s) != 0);
    uk_map_hud_set(s_hud, s);
    uk_show(s_trip, !s->map_clean);   // 清爽模式（#w）不显示剩余里程和到达时间
    int deg = 0;
    uk_arw_t kind = nav ? uk_nav_arrow(s, &deg) : UK_ARW_NONE;
    uk_arrow_set(s_arrow, kind, deg, P->text, P->text);
    uk_timg_update(s_road, s);
    road_shadow(s);

    uk_text(s_act, "%s", nav ? uk_nav_action(s) : "--");
    if (nav && s->nav_dir != 'A') {
        char num[12];
        const char *unit;
        uk_dist(s->nav_dist_m, num, sizeof num, &unit);
        uk_text(s_num, "%s", num);
        uk_text(s_unit, "%s", unit);
    } else {
        uk_text(s_num, "--");
        uk_text(s_unit, "");
    }
    // 数字和单位作为一组水平居中（组心 x≈240），数字顶 y≈375
    lv_obj_update_layout(s_num);
    lv_obj_update_layout(s_unit);
    int w = lv_obj_get_width(s_num) + 4 + lv_obj_get_width(s_unit);
    lv_obj_set_pos(s_num, 240 - w / 2, 376);
    lv_obj_align_to(s_unit, s_num, LV_ALIGN_OUT_RIGHT_BOTTOM, 4, -6);

    if (nav && s->trip_on) {
        char eta[8], rm[16];
        uk_trip_text(s, eta, sizeof eta, rm, sizeof rm);
        uk_text(s_trip, "%s  %s", rm, eta);
    } else {
        uk_text(s_trip, "--");
    }
}

static void tap(int x, int y)
{
    (void)x;
    (void)y;
    s_pal = (s_pal + 1) % NPAL;
    lv_obj_clean(s_root);
    create(s_root);
    update(&s_last);
}

const dial_t dial_car_junction = {"junction", create, update, NULL, tap, DIAL_MAIN, &s_pal, NPAL};
