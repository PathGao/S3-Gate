// 摩托 · 小地图：11 套地图风格，点一下屏幕换下一套。
// 底图和路线是手机推来的（'M' type 3 四类颜色、type 2 路线，uk_map.c），车头朝上、跟着 pos_hdg 转，每套配四类颜色。
// 没有底图时照旧只画底色；装饰底纹（蓝图细网格、雷达同心圈和扫描扇、罗盘六边形和刻度圈）盖在地图上。
// 车速、自车位置标记、指北标记（随 pos_hdg 转）、导航方向和距离的胶囊（D45：先留着）。
#include <math.h>
#include "uk.h"
#include "uk_map.h"
#include "app.h"

enum { DECO_NONE, DECO_GRID, DECO_RADAR, DECO_COMPASS };

typedef struct {
    uint32_t bg;        // 地图底色（街区的颜色）
    uint32_t speed;     // 车速数字
    uint32_t route;     // 导航提示的箭头颜色（路线色）
    uint8_t shade;      // 屏幕边缘的暗角：r>205 处变暗
    uint8_t deco;
} pal_t;

#define PAL_N 11
// 每套的地图四类颜色（街区 道路 绿地 水面）；路线色用 pal_t.route
static const uint32_t MAPC[PAL_N][4] = {
    {0xDDDDDD, 0x2E2E2E, 0x59BE58, 0x4992DC},   // 01
    {0xE5DACB, 0x2B2B30, 0x71C369, 0x49C6DC},   // 02
    {0x394141, 0x9EA6AD, 0x406539, 0x28517B},   // 03
    {0x020507, 0x0298B5, 0x002117, 0x170837},   // 04
    {0xEDE3C3, 0xF4BA68, 0xC4D69A, 0x99C7D5},   // 05
    {0x020202, 0x383838, 0x071408, 0x070C15},   // 06
    {0x07295B, 0xE6F6FE, 0x174982, 0x2865AA},   // 07
    {0x8AC472, 0xE6FCD5, 0x306A51, 0x05171B},   // 08
    {0x021908, 0x096A33, 0x013317, 0x00121A},   // 09
    {0x080D19, 0x293652, 0x091624, 0x081632},   // 10
    {0x787B63, 0xA8A890, 0x395430, 0x3E4E48},   // 11
};
#define ROUTE_08 0x0A0A0A   // 08 掌机像素绿的路线近黑（提示箭头另用浅绿）

static const pal_t PAL[PAL_N] = {
    {0xDDDDDD, 0xF5F5F5, 0xA846F8, 1, DECO_NONE},     // 01 浅灰
    {0xE5DACB, 0x7EF0F8, 0xF850C6, 1, DECO_NONE},     // 02 罪恶都市米色
    {0x394141, 0xF5F5F5, 0xA660FC, 1, DECO_NONE},     // 03 GTA 深灰
    {0x020507, 0xB8F8F4, 0xF509A6, 0, DECO_NONE},     // 04 赛博霓虹
    {0xEDE3C3, 0xF4F5F2, 0xB61B1E, 0, DECO_NONE},     // 05 复古纸
    {0x020202, 0xF5F5F5, 0xFEFDFE, 0, DECO_NONE},     // 06 极简黑白
    {0x07295B, 0xF3F5F5, 0xFCD84F, 0, DECO_GRID},     // 07 蓝图网格
    {0x8AC472, 0xEAF8DA, 0xEAF8DA, 0, DECO_NONE},     // 08 掌机像素绿（路线近黑，提示箭头改用浅绿）
    {0x021908, 0x96F8B0, 0x5CFF8D, 0, DECO_RADAR},    // 09 雷达扫描
    {0x080D19, 0xF6EAB0, 0xFCB810, 0, DECO_COMPASS},  // 10 寻宝罗盘
    {0x67725A, 0xF5F6F5, 0x10E8FE, 1, DECO_NONE},     // 11 卫星图
};

#define C_INK    0x0A0A0A   // 数字描边、标记描边
#define C_BADGE  0x2A2A2A
#define C_WHITE  0xFFFFFF
#define C_NOFIX  0x9A9A9A   // 没有位置时自车标记变灰
// 罗盘（10）
#define C_HEX    0x222636
#define C_TICK   0x4C4C48
#define C_MAJOR  0xDCB64F
#define C_AMBER  0xF8C42E
#define C_CARD   0x8C826C
// 蓝图（07）
#define C_FINE   0x1D4075
// 雷达（09）
#define C_RING   0x1F5A34
#define C_SWEEP  0xB8FFD0

enum {
    SPEED_Y = 46,                 // 车速数字的竖直中心
    BADGE_X = 159, BADGE_Y = 30, BADGE_D = 29,
    MK_X = 233,                   // 自车标记：尖 (233,251)，两翼 (223,276)(244,276)，凹口 (233,271)
    RADAR_CY = 262,               // 雷达同心圈圆心（自车标记处）
    CARD_R = 197,                 // 罗盘字母半径
    HINT_Y = 380,                 // 导航提示中心
};

// 地图叠加（G5、G8、G16）：浅底四套（01 02 05 11）路况用常见的黄橙深红；深底几套提亮一档。08 掌机绿按它的四个绿阶
#define OVL_LIGHT(g) UK_OVL_LIGHT(g, 0x1A1A1A)
#define OVL_DARK(g)  UK_OVL_DARK(g, 0xF2F2F2)
static const uk_map_ovl_t OVL[PAL_N] = {
    OVL_LIGHT(0xA9A9A9),   // 01
    OVL_LIGHT(0xB5A894),   // 02
    OVL_DARK(0x6B7575),    // 03
    OVL_DARK(0x245A66),    // 04
    OVL_LIGHT(0xC9B98F),   // 05
    OVL_DARK(0x5A5A5A),    // 06
    OVL_DARK(0x3E6AA6),    // 07
    {{0x306A51, 0x13392A, 0x05171B}, {0xE6FCD5, 0x306A51, 0x05171B}, 0x5E9A52, 3, 30, 22, 0x05171B},   // 08
    OVL_DARK(0x1E6B3C),    // 09
    OVL_DARK(0x4A4E5E),    // 10
    OVL_LIGHT(0x9A9C84),   // 11
};
// 限速牌在右上（避开车速和指北标记），巡航标签在自车标记和导航提示之间
static const uk_map_hud_t HUD = {330, 96, 229, 6, 332, C_WHITE, C_BADGE, &font_mb_28};

static int s_pal;   // 配色：换表盘回来不丢
static uk_map_style_t s_mst;   // 当前这套的地图样式（apply_pal 填）
static lv_obj_t *s_map;
static lv_obj_t *s_root, *s_deco, *s_badge, *s_badge_n, *s_card[4], *s_speed;
static lv_obj_t *s_marker, *s_hint, *s_hint_arrow, *s_hint_dist, *s_hud;
static int s_hdg;
static bool s_fix;
static DIAL_BSS ride_state_t s_last;

// ---- 车速：四周 8 份黑字垫底当描边 ----
static lv_obj_t *outlined(lv_obj_t *p, const lv_font_t *f, int cy, int stroke, int scale)
{
    lv_obj_t *g = lv_obj_create(p);
    lv_obj_remove_style_all(g);
    lv_obj_remove_flag(g, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(g, 200, f->line_height + 2 * stroke);
    lv_obj_align(g, LV_ALIGN_CENTER, 0, cy - UK_C);
    if (scale != 256) {   // 等比缩放，只用 90%–110%
        lv_obj_set_style_transform_pivot_x(g, lv_pct(50), 0);
        lv_obj_set_style_transform_pivot_y(g, lv_pct(50), 0);
        lv_obj_set_style_transform_scale(g, scale, 0);
    }
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++)
            if (dx || dy) uk_label(g, f, C_INK, LV_ALIGN_CENTER, dx * stroke, dy * stroke);
    uk_label(g, f, C_WHITE, LV_ALIGN_CENTER, 0, 0);
    return g;
}

static void outlined_set(lv_obj_t *g, const lv_font_t *f, const char *t, uint32_t c)
{
    uint32_t n = lv_obj_get_child_count(g);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_set_style_text_font(lv_obj_get_child(g, i), f, 0);
        uk_text(lv_obj_get_child(g, i), "%s", t);
    }
    uk_color(lv_obj_get_child(g, n - 1), c);
}

// ---- 装饰底纹 ----
static void line(lv_layer_t *L, lv_draw_line_dsc_t *d, float x1, float y1, float x2, float y2)
{
    d->p1.x = x1; d->p1.y = y1; d->p2.x = x2; d->p2.y = y2;
    lv_draw_line(L, d);
}

static void deco_draw(lv_event_t *e)
{
    lv_layer_t *L = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    float ox = a.x1, oy = a.y1;
    const pal_t *P = &PAL[s_pal];
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);

    if (P->deco == DECO_GRID) {
        // 蓝图细网格：36 px 一格、2 px 浅蓝线
        d.color = lv_color_hex(C_FINE);
        d.width = 2;
        for (int k = 0; k * 36 <= UK_W; k++) {
            float v = 17 + k * 36;
            line(L, &d, ox + v, oy, ox + v, oy + UK_W);
            line(L, &d, ox, oy + v, ox + UK_W, oy + v);
        }
    } else if (P->deco == DECO_RADAR) {
        // 雷达：以自车为圆心 75/150/225 三圈细线，右上方一把静止的扫描扇（一束细线）
        lv_draw_arc_dsc_t r;
        lv_draw_arc_dsc_init(&r);
        r.color = lv_color_hex(C_RING);
        r.center.x = ox + UK_C;
        r.center.y = oy + RADAR_CY;
        r.width = 1;
        r.start_angle = 0;
        r.end_angle = 360;
        for (int k = 1; k <= 3; k++) {
            r.radius = 75 * k;
            lv_draw_arc(L, &r);
        }
        d.color = lv_color_hex(C_SWEEP);
        d.width = 1;
        const int N = 40;
        for (int k = 0; k < N; k++) {
            float t = (float)k / (N - 1);
            float b = (27.0f + 25.0f * t) * 3.14159265f / 180.0f;   // 方位角 27° 到 52°，52° 一侧最亮
            d.opa = (lv_opa_t)(40 + 190 * t);
            line(L, &d, ox + MK_X + 3, oy + 256, ox + MK_X + 3 + 260 * sinf(b), oy + 256 - 260 * cosf(b));
        }
    } else if (P->deco == DECO_COMPASS) {
        // 六边形网格（平顶，边长 27）
        d.color = lv_color_hex(C_HEX);
        d.width = 2;
        const float s = 27.0f, h = 0.8660254f * s;
        for (int col = -1; col * 1.5f * s < UK_W + s; col++) {
            for (int row = -1; row * 2 * h < UK_W + 2 * h; row++) {
                float cx = ox + 8 + col * 1.5f * s, cy = oy + 4 + row * 2 * h + ((col & 1) ? h : 0);
                // 每格画左上、上、右上三条边，相邻格补齐其余的
                float px[4] = {cx - s, cx - s / 2, cx + s / 2, cx + s};
                float py[4] = {cy, cy - h, cy - h, cy};
                for (int i = 0; i < 3; i++) line(L, &d, px[i], py[i], px[i + 1], py[i + 1]);
            }
        }
        // 刻度圈：每 5° 一根，正东南西北四根琥珀长刻度。整圈随航向转（北在 -hdg）
        for (int k = 0; k < 72; k++) {
            bool major = k % 18 == 0;
            float b = (k * 5 - s_hdg) * 3.14159265f / 180.0f;
            float r0 = major ? 209 : 220, r1 = 228;
            d.color = lv_color_hex(major ? C_MAJOR : C_TICK);
            d.width = major ? 3 : 2;
            line(L, &d, ox + UK_C + r0 * sinf(b), oy + UK_C - r0 * cosf(b), ox + UK_C + r1 * sinf(b), oy + UK_C - r1 * cosf(b));
        }
    }
    if (P->shade) {
        // 边缘暗角：r 207 往外线性变暗，到 233 盖 55% 黑
        lv_draw_arc_dsc_t r;
        lv_draw_arc_dsc_init(&r);
        r.color = lv_color_hex(C_INK);
        r.center.x = ox + UK_C;
        r.center.y = oy + UK_C;
        r.width = 2;
        r.start_angle = 0;
        r.end_angle = 360;
        for (int rr = 209; rr <= 235; rr += 2) {
            r.radius = rr;
            r.opa = (lv_opa_t)LV_CLAMP(0, (rr - 1 - 207) * 140 / 26, 255);
            lv_draw_arc(L, &r);
        }
    }
}

// ---- 自车标记：白色箭头，黑描边 ----
static void tri(lv_layer_t *L, lv_draw_triangle_dsc_t *d, float x0, float y0, float x1, float y1, float x2, float y2)
{
    d->p[0].x = x0; d->p[0].y = y0; d->p[1].x = x1; d->p[1].y = y1; d->p[2].x = x2; d->p[2].y = y2;
    lv_draw_triangle(L, d);
}

static void marker_draw(lv_event_t *e)
{
    lv_layer_t *L = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    float x = a.x1, y = a.y1;   // 物体左上角 = 画布 (MK_X-20, 240)
    float cx = x + 20;
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color = lv_color_hex(C_INK);
    tri(L, &d, cx, y + 7.5f, cx - 14, y + 42, cx, y + 34);
    tri(L, &d, cx, y + 7.5f, cx, y + 34, cx + 14.5f, y + 42);
    d.color = lv_color_hex(s_fix ? C_WHITE : C_NOFIX);
    tri(L, &d, cx, y + 11, cx - 10, y + 36, cx, y + 31);
    tri(L, &d, cx, y + 11, cx, y + 31, cx + 11, y + 36);
}

// 车在自车标记的中间 (233, 264)；每屏幕像素 1.2 米，车到圆边最远约 317 m（手机每 300 m 推一张 1.24 km 见方的图）
static void map_style(void)
{
    const pal_t *P = &PAL[s_pal];
    s_mst = (uk_map_style_t){0, 0, UK_W, UK_W, 0, MK_X, 264, 1.2f, {0}, MAPC[s_pal][0],
                             s_pal == 7 ? ROUTE_08 : P->route, C_INK, 0, 8, 0, false, true};
    for (int i = 0; i < 4; i++) s_mst.col[i] = MAPC[s_pal][i];
    s_mst.block = s_pal == 7 ? 3 : 0;   // 08 掌机像素绿：底图 3×3 大像素
    s_mst.ovl = &OVL[s_pal];
}

static void apply_pal(void)
{
    const pal_t *P = &PAL[s_pal];
    map_style();
    lv_obj_invalidate(s_map);
    uk_bg(s_root, P->bg);
    bool compass = P->deco == DECO_COMPASS;
    uk_show(s_badge, !compass);
    lv_obj_invalidate(s_deco);
}

static void create(lv_obj_t *p)
{
    s_hdg = 0;
    s_fix = false;
    s_last = (ride_state_t){0};
    s_root = uk_box(p, UK_W, UK_W, 0, PAL[0].bg, 0, LV_ALIGN_CENTER, 0, 0);
    map_style();
    s_map = uk_map(s_root, &s_mst);

    s_deco = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_deco);
    lv_obj_remove_flag(s_deco, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_deco, UK_W, UK_W);
    lv_obj_center(s_deco);
    lv_obj_add_event_cb(s_deco, deco_draw, LV_EVENT_DRAW_MAIN, NULL);

    // 指北标记：深灰圆、黑边、白 N，N 随航向转
    s_badge = uk_box(s_root, BADGE_D, BADGE_D, LV_RADIUS_CIRCLE, C_BADGE, 0, LV_ALIGN_CENTER,
                     BADGE_X - UK_C, BADGE_Y - UK_C);
    lv_obj_set_style_border_color(s_badge, lv_color_hex(C_INK), 0);
    lv_obj_set_style_border_width(s_badge, 3, 0);
    s_badge_n = uk_label(s_badge, &font_cnb_16, C_WHITE, LV_ALIGN_CENTER, 0, 0);
    lv_label_set_text(s_badge_n, "N");

    // 罗盘字母（10）：N 琥珀亮，E S W 暗灰金
    static const char *const CARD[4] = {"N", "E", "S", "W"};
    for (int i = 0; i < 4; i++) {
        s_card[i] = uk_label(s_root, &font_cnb_16, i == 0 ? C_AMBER : C_CARD, LV_ALIGN_CENTER, 0, 0);
        lv_label_set_text(s_card[i], CARD[i]);
    }

    // 数字用窄而粗的圆头无衬线：Noto Sans SC Bold 38 放大到 110%（数字高 31）。它没有「-」，「--」用 Montserrat ExtraBold 40
    s_speed = outlined(s_root, &font_nsb_38, SPEED_Y, 3, 281);

    s_marker = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_marker);
    lv_obj_remove_flag(s_marker, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(s_marker, 40, 48);
    lv_obj_set_pos(s_marker, MK_X - 20, 240);
    lv_obj_add_event_cb(s_marker, marker_draw, LV_EVENT_DRAW_MAIN, NULL);

    // 导航提示：路线没有数据可画，用转向箭头加距离代替
    s_hint = uk_box(s_root, 132, 42, 21, C_BADGE, 0, LV_ALIGN_CENTER, 0, HINT_Y - UK_C);
    lv_obj_set_style_border_color(s_hint, lv_color_hex(C_INK), 0);
    lv_obj_set_style_border_width(s_hint, 2, 0);
    s_hint_arrow = uk_arrow(s_hint, 30, 30, 1);
    lv_obj_align(s_hint_arrow, LV_ALIGN_LEFT_MID, 10, 0);
    s_hint_dist = uk_label(s_hint, &font_rcb_21, C_WHITE, LV_ALIGN_CENTER, 18, 0);
    s_hud = uk_map_hud(s_root, &HUD);

    apply_pal();
}

static void update(const ride_state_t *s)
{
    const pal_t *P = &PAL[s_pal];
    s_last = *s;
    uk_map_update(s_map, s);
    uk_map_hud_set(s_hud, s);

    char buf[8];
    bool ok = uk_speed_ok(s);
    if (ok) snprintf(buf, sizeof buf, "%d", uk_speed(s) % 1000);
    outlined_set(s_speed, ok ? &font_nsb_38 : &font_mxb_40, ok ? buf : "--", P->speed);

    // 航向：有位置才用 pos_hdg，没有就按北朝上。地图画着时用地图平滑过的朝向，指北标记、罗盘圈和地图一起转
    bool fix = s->pos_ok;
    int hdg = fix ? (int)lroundf(uk_map_hdg(s_map, (float)(((s->pos_hdg % 360) + 360) % 360))) % 360 : 0;
    if (fix != s_fix) {
        s_fix = fix;
        lv_obj_invalidate(s_marker);
    }
    if (hdg != s_hdg) {
        s_hdg = hdg;
        lv_obj_invalidate(s_deco);
    }
    lv_obj_set_style_transform_pivot_x(s_badge_n, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(s_badge_n, lv_pct(50), 0);
    lv_obj_set_style_transform_rotation(s_badge_n, -hdg * 10, 0);
    lv_obj_set_style_transform_scale(s_badge_n, 282, 0);   // 等比 110%：N 高 13
    for (int i = 0; i < 4; i++) {
        float b = (i * 90 - hdg) * 3.14159265f / 180.0f;
        lv_obj_align(s_card[i], LV_ALIGN_CENTER, (int)lroundf(CARD_R * sinf(b)), (int)lroundf(-CARD_R * cosf(b)));
        // 转到正上方 ±14° 内会压到车速，只留刻度不显示字母
        int up = ((i * 90 - hdg) % 360 + 540) % 360 - 180;
        uk_show(s_card[i], PAL[s_pal].deco == DECO_COMPASS && (up > 14 || up < -14));
    }

    // 导航方向和距离
    bool nav = s->phone_connected && s->nav_active && !uk_nav_stale(s);
    uk_show(s_hint, nav);
    if (nav) {
        int deg = 0;
        uk_arw_t kind = uk_nav_arrow(s, &deg);
        uk_arrow_set(s_hint_arrow, kind, deg, P->route, P->route);
        char num[12];
        const char *unit;
        uk_dist(s->nav_dist_m, num, sizeof num, &unit);
        uk_text(s_hint_dist, "%.*s %s", 8, num, unit);
    }
}

static void tap(int x, int y)
{
    (void)x;
    (void)y;
    s_pal = (s_pal + 1) % PAL_N;
    apply_pal();
    update(&s_last);
}

const dial_t dial_moto_map = {"map", create, update, NULL, tap, DIAL_MAIN, &s_pal, PAL_N};
