// 汽车 · 上地图下诱导。三套配色，点一下屏幕依次切换：0 = 浅蓝地图，1 = 深蓝夜间，2 = 暗底。
// 地图：手机推来的底图和路线（uk_map.c）画在地图区，车头朝上，车在车标处；三套各配四类颜色和路线色。
// 没有底图时只留地图底色、车标和道路标签位置。
#include "uk.h"
#include "uk_map.h"
#include "app.h"

// 地图下边界 y=307，诱导文字三行都以屏幕中线居中。
#define MAP_BOTTOM 307
#define GUIDANCE_COLOR 0xC8CCD7
#define DIST_Y 357
#define DIST_MIN_X 156

typedef struct {
    uint32_t bg, map, tag, tag_text, guide, unit, road;
    int map_bottom, tag_y;
    bool road2;            // 地图里车标上方的第二个路名（只有配色 0 有）
    int car_x;             // 0 = 空心三角；否则实心三角的中心 x
    uint32_t car;
    // 箭头：框宽高、杆宽倍数、框左上角；open_v = 开口 V 形头（配色 1、2），头宽、头长、叉臂粗细（杆宽为单位）
    int aw, ah, ax, ay;
    float ak;
    bool open_v;
    float hw, hl, pen;
    const lv_font_t *dist;   // 距离数字（配色 1、2 是细体，用 Lato 60、71）
    int dist_y;
} pal_t;

static const pal_t PAL[3] = {
    {0x12181D, 0xAFBEDF, 0x788392, 0xBCC4D6, GUIDANCE_COLOR, 0x969AA1, 0xBABEC2, MAP_BOTTOM, 45, true, 0, 0, 50, 74, 81, 319, 1.1f, false, 4.8f, 2.6f, 0, &font_num_64, DIST_Y},
    // 配色 1：地图紫蓝、诱导区灰紫，路名底下一块比地图略深的框，车标是白色实心三角
    {0x302838, 0x372E68, 0x30285C, 0xC8C0EE, 0xC4CCF4, 0x9C9CC0, 0xB4B8E0, 313, 56, false, 234, 0xD8E0F0, 70, 70, 68, 330, 3.0f, true, 5.2f, 3.3f, 1.0f, &font_lato_60, 365},
    // 配色 2：地图和诱导区同一块暗灰底，路名没有框
    {0x434C58, 0x434C58, 0, 0xD4D4D4, 0xE6ECF6, 0xB0B8C4, 0xD6DCE8, MAP_BOTTOM, 50, false, 247, 0xE4E8F0, 94, 70, 59, 323, 1.7f, true, 3.6f, 3.6f, 1.4f, &font_lato_71, DIST_Y},
};

// 地图：车在车标中间，每像素 1.2 米（车到圆边最远约 300 m）
// 走过的路线：配色 0、1 车后那段照样是路线色，画；配色 2 车后没有路线，不画
// 地图叠加（G5）：配色 0 浅底、配色 1 2 深底；限速牌在地图左侧，巡航标签在路名和车标之间
static const uk_map_ovl_t OVL_S[3] = {UK_OVL_LIGHT(0x8E9CBE, 0x1A1F26), UK_OVL_DARK(0x5A5090, 0xF2F2F2), UK_OVL_DARK(0x6A7480, 0xF2F2F2)};
static const uk_map_hud_t HUD[3] = {
    {100, 170, 229, 6, 222, 0xFFFFFF, 0x1A3F9A, &font_mb_28},
    {100, 170, 229, 6, 222, 0xFFFFFF, 0x1F1A40, &font_mb_28},
    {100, 170, 229, 6, 222, 0xFFFFFF, 0x22303E, &font_mb_28},
};
static lv_obj_t *s_hud;
static const uk_map_style_t MAP[3] = {
    {0, 0, UK_W, MAP_BOTTOM, 0, 230, 264, 1.2f, {0xAFBEDF, 0xF4F6FB, 0x9CCB9E, 0x7FA4DA}, 0xAFBEDF, 0x2F6FE8, 0x1A3F9A, 0x2F6FE8, 9, 1, true, false, .ovl = &OVL_S[0]},
    {0, 0, UK_W, 313, 0, 234, 271, 1.2f, {0x372E68, 0x54489A, 0x2F4A5E, 0x2A2A80}, 0x372E68, 0xF5B52E, 0x1F1A40, 0xF5B52E, 9, 1, true, false, .ovl = &OVL_S[1]},
    {0, 0, UK_W, MAP_BOTTOM, 0, 247, 271, 1.2f, {0x434C58, 0x66717F, 0x3C5148, 0x34465E}, 0x434C58, 0x3DA5FF, 0x22303E, 0, 9, 1, false, false, .ovl = &OVL_S[2]},
};

static int s_pal;
static lv_obj_t *s_root, *s_map;
static DIAL_BSS ride_state_t s_last;
static lv_obj_t *s_arrow, *s_arrow_missing, *s_action, *s_dist, *s_stale, *s_road, *s_road_none;

// 地图中心的本车三角：只有黑色描边，内部透出地图底色
static const lv_point_precise_t s_car_pts[] = {{19, 1}, {38, 39}, {1, 39}, {19, 1}};

// 拐法用共用默认（圆弧、各方向同一比例），各配色只定箭头头的样子
static void set_arrow_style(void)
{
    uk_arrow_style_t style = uk_arrow_default_style;
    style.head_width = PAL[s_pal].hw;
    style.head_length = PAL[s_pal].hl;
    if (PAL[s_pal].open_v) {
        style.head = UK_ARROW_OPEN_V;
        style.head_pen = PAL[s_pal].pen;
    }
    uk_arrow_set_style(s_arrow, &style);
}

// 配色 1、2 的车标：实心三角，宽 25、高 28
static void car_draw(lv_event_t *e)
{
    const pal_t *P = &PAL[s_pal];
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color = lv_color_hex(P->car);
    d.p[0] = (lv_point_precise_t){a.x1 + 12.5f, a.y1};
    d.p[1] = (lv_point_precise_t){a.x1 + 25, a.y1 + 28};
    d.p[2] = (lv_point_precise_t){a.x1, a.y1 + 28};
    lv_draw_triangle(lv_event_get_layer(e), &d);
}

static void create(lv_obj_t *p)
{
    const pal_t *P = &PAL[s_pal];
    s_root = p;
    uk_bg(p, P->bg);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);

    // 没有地图几何和道路名称，保留地图分区、车标与道路标签位置。
    lv_obj_t *map = uk_box(p, UK_W, P->map_bottom, 0, P->map, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    s_map = uk_map(map, &MAP[s_pal]);
    lv_obj_t *tag = uk_box(map, 234, 36, 2, P->tag, 0, LV_ALIGN_TOP_MID, -2, P->tag_y);
    if (!P->tag) lv_obj_set_style_bg_opa(tag, LV_OPA_TRANSP, 0);
    uk_text(uk_label(tag, &font_cn_24, P->tag_text, LV_ALIGN_CENTER, 0, 0), "--");
    if (P->road2) uk_text(uk_label(map, &font_cn_24, 0x566080, LV_ALIGN_TOP_MID, 2, 221), "--");

    if (P->car_x) {
        lv_obj_t *car = uk_box(map, 26, 29, 0, 0, 0, LV_ALIGN_TOP_LEFT, P->car_x - 13, 255);
        lv_obj_set_style_bg_opa(car, LV_OPA_TRANSP, 0);
        lv_obj_add_event_cb(car, car_draw, LV_EVENT_DRAW_MAIN, NULL);
    } else {
        lv_obj_t *car = lv_line_create(map);
        lv_line_set_points(car, s_car_pts, 4);
        lv_obj_set_style_line_width(car, 2, 0);
        lv_obj_set_style_line_color(car, lv_color_hex(0x1A1F26), 0);
        lv_obj_set_pos(car, 211, 238);
    }

    s_stale = uk_label(map, &font_cnb_24, 0x802922, LV_ALIGN_TOP_MID, 0, 124);
    uk_text(s_stale, "数据中断");
    uk_show(s_stale, false);

    s_arrow = uk_arrow(p, P->aw, P->ah, P->ak);
    set_arrow_style();
    lv_obj_align(s_arrow, LV_ALIGN_TOP_LEFT, P->ax, P->ay);
    s_arrow_missing = uk_label(p, &font_cnb_32, P->guide, LV_ALIGN_TOP_LEFT, 90, 329);
    uk_text(s_arrow_missing, "--");

    s_action = uk_label(p, &font_cnb_32, P->guide, LV_ALIGN_TOP_MID, 0, 312);
    s_dist = uk_numunit(p, P->dist, &font_cn_24, P->guide, P->unit, LV_ALIGN_TOP_MID, 0, P->dist_y);
    // 底部路名：手机发来的文字图（'B' 栏 0），没有时「--」
    s_road_none = uk_label(p, &font_cn_24, P->road, LV_ALIGN_TOP_MID, 0, 411);
    uk_text(s_road_none, "--");
    s_road = uk_timg(p, 0, 411, LV_OPA_COVER);
    lv_obj_set_style_image_recolor(s_road, lv_color_hex(P->road), 0);
    s_hud = uk_map_hud(p, &HUD[s_pal]);
}

static void update(const ride_state_t *s)
{
    s_last = *s;
    uk_map_update(s_map, s);
    uk_map_hud_set(s_hud, s);
    bool stale = uk_nav_stale(s);
    bool nav = s->phone_connected && s->nav_active && !stale;
    uk_show(s_stale, stale);
    uk_show(s_arrow, nav);
    uk_show(s_arrow_missing, !nav);

    if (nav) {
        int deg;
        uk_arw_t kind = uk_nav_arrow(s, &deg);
        uk_arrow_set(s_arrow, kind, deg, PAL[s_pal].guide, 0);
    }
    uk_text(s_action, "%s", nav ? uk_nav_action(s) : "--");
    bool road = uk_timg_update(s_road, s);
    uk_show(s_road_none, !road);

    char num[12];
    const char *unit = "";
    const lv_font_t *font = &font_cn_32;
    const char *value = "--";
    if (nav && s->nav_dist_m >= 0) {
        uk_dist(s->nav_dist_m, num, sizeof num, &unit);
        value = num;
        // 极长公里数换窄体，保留完整读数。
        font = s->nav_dist_m >= 1000000 ? &font_rc_40 : PAL[s_pal].dist;
    }

    lv_obj_t *number = lv_obj_get_child(s_dist, 0);
    if (lv_obj_get_style_text_font(number, 0) != font) {
        lv_obj_t *u = lv_obj_get_child(s_dist, 1);
        int d = font->base_line - font_cn_24.base_line;
        lv_obj_set_style_text_font(number, font, 0);
        lv_obj_set_style_pad_bottom(number, d < 0 ? -d : 0, 0);
        lv_obj_set_style_pad_bottom(u, d > 0 ? d : 0, 0);
    }
    uk_numunit_set(s_dist, value, unit);

    // 正常居中；读数长到会贴近左边箭头时，左缘停在 x=156，离箭头至少 10 px。
    lv_obj_update_layout(s_dist);
    int w = lv_obj_get_width(s_dist);
    int dy = PAL[s_pal].dist_y;
    if (UK_C - w / 2 < DIST_MIN_X) lv_obj_align(s_dist, LV_ALIGN_TOP_LEFT, DIST_MIN_X, dy);
    else lv_obj_align(s_dist, LV_ALIGN_TOP_MID, 0, dy);
}

static void tap(int x, int y)
{
    (void)x;
    (void)y;
    s_pal = (s_pal + 1) % 3;
    lv_obj_t *p = s_root;
    lv_obj_clean(p);
    create(p);
    update(&s_last);
}

// 已并入 C59（car_junction.c 的配色 1–3），不再单独给人选：DIAL_HIDDEN，代码先留着
const dial_t dial_car_split = {"split", create, update, NULL, tap, DIAL_HIDDEN, &s_pal, 3, .own_stale = true};
