// 摩托 · 龙珠雷达。中间是手机推来的底图和路线（uk_map.c，'M' type 3 / type 5 底图、type 2 路线），车头朝上、跟着 #p 朝向转：
// 雷达配色，街区、绿地、水面都涂底绿，道路是暗一点的绿，路线是黄线深边；网格盖在地图上面。
// 定位针是本车（地图画着才显示），龙珠在路线终点（导航中、终点在圆内才显示）。没有位置或底图时只剩网格，不画示意路线。
#include "uk.h"
#include "uk_map.h"
#include "app.h"
#include <math.h>
#include <stdlib.h>

#define C_BG          0x31DA39
#define C_GRID        0x22C32A
#define C_AXIS        0x047406
#define C_EDGE_GRID   0x148C1B
#define C_RING        0x109818
#define C_MAP_EDGE    0x24351A
#define C_MAP_LINE    0xFFFF83
#define C_ROAD        0x26C22E   // 底图道路：比底绿暗一点，雷达上只是淡淡的路网
#define C_INK         0x102D17
#define C_WHITE       0xFFFDF4
#define C_BADGE_ARROW 0xFFFFFF
#define C_BADGE_DIST  0xD0E9D6
#define GRID_STEP     40
#define GRID_R        233
#define BADGE_W       85
#define BADGE_H       63
#define BALL_SIZE     46
#define CAR_X         233   // 本车（定位针）在画布上的位置；地图车头朝上，每像素 1.2 米（同 M03）
#define CAR_Y         302
#define BALL_R_MAX    205   // 龙珠中心离屏心超过这个就不画（出圆）

// 地图叠加（G5）：亮绿底上黄、橙、深红看得清；弯急的「缓」用白（绿在绿底上看不见）。巡航标签和导航提示同一个深绿
static const uk_map_ovl_t OVL = {{0xFFE14A, 0xFF7A1E, 0xB0101A}, {0xFFFFFF, 0xFFE14A, 0xD0101A}, 0x1E8A2A, 3, 30, 22, 0x0A3A12};
static const uk_map_hud_t HUD = {112, 170, 229, 6, 136, 0xB8FFD0, 0x0A3A12, &font_mb_28};
static const uk_map_style_t MAP = {0, 0, UK_W, UK_W, 0, CAR_X, CAR_Y, 1.2f, {C_BG, C_ROAD, C_BG, C_BG}, C_BG,
                                   C_MAP_LINE, C_MAP_EDGE, 0, 9, 2, false, false, .ovl = &OVL};
static lv_obj_t *s_hud;

static lv_obj_t *s_badge, *s_badge_arrow, *s_badge_dist, *s_msg, *s_alert;
static lv_obj_t *s_speed, *s_map, *s_mapimg, *s_ball;
// 路线终点（平面米）：地图换了（map_seq）才重找一次
static uint8_t s_dest_seq;
static int s_dest_frame;
static bool s_dest_ok, s_dest_have;
static int32_t s_dest_x, s_dest_y;

#define BADGE_ARW_W   39   // 奇数：框中心落在整像素上，左右两向取整对称
#define BADGE_ARW_H   30

// 转向牌只画固定方向（D3 O1）：uk_nav_arrow 已把角度取整到 45° 一档。共用 uk_arrow 的默认样式就是照这块牌子
// 定的：各档 27 px 高、杆宽 6 px、箭头头 16×13 px，拐弯和掉头同一个圆弧（中心线半径 7 px，内 4、外 10）。
static lv_obj_t *outlined_label(lv_obj_t *p, const lv_font_t *font, int y,
                                int stroke, int width, int scale)
{
    lv_obj_t *group = lv_obj_create(p);
    lv_obj_remove_style_all(group);
    lv_obj_remove_flag(group, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(group, width, font->line_height + 2 * stroke);
    if (scale != 256) {
        lv_obj_set_style_transform_pivot_x(group, lv_pct(50), 0);
        lv_obj_set_style_transform_pivot_y(group, lv_pct(50), 0);
        lv_obj_set_style_transform_scale(group, scale, 0);
    }
    lv_obj_align(group, LV_ALIGN_TOP_MID, 0, y);
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            if (dx || dy)
                uk_label(group, font, C_INK, LV_ALIGN_CENTER, dx * stroke, dy * stroke);
        }
    }
    uk_label(group, font, C_WHITE, LV_ALIGN_CENTER, 0, 0);
    return group;
}

static void outlined_text(lv_obj_t *group, const char *text)
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(group); i++)
        uk_text(lv_obj_get_child(group, i), "%s", text);
}

static void grid_draw(lv_event_t *e)
{
    lv_obj_t *grid = lv_event_get_target(e);
    lv_area_t bounds;
    lv_obj_get_coords(grid, &bounds);
    lv_layer_t *layer = lv_event_get_layer(e);
    int cx = bounds.x1 + UK_C;
    int cy = bounds.y1 + UK_C;
    for (int i = -5; i <= 5; i++) {
        int off = i * GRID_STEP;
        int half = (int)sqrtf(GRID_R * GRID_R - off * off);
        lv_draw_line_dsc_t d;
        lv_draw_line_dsc_init(&d);
        d.color = lv_color_hex(i == 0 ? C_AXIS : (abs(i) == 5 ? C_EDGE_GRID : C_GRID));
        d.width = i == 0 ? 2 : 1;
        d.p1 = (lv_point_precise_t){cx - half, cy + off};
        d.p2 = (lv_point_precise_t){cx + half, cy + off};
        lv_draw_line(layer, &d);
        d.p1 = (lv_point_precise_t){cx + off, cy - half};
        d.p2 = (lv_point_precise_t){cx + off, cy + half};
        lv_draw_line(layer, &d);
    }
    // r≈230.5 有一圈 1 px 深绿边线，外侧仍是底绿。
    lv_draw_arc_dsc_t ring;
    lv_draw_arc_dsc_init(&ring);
    ring.color = lv_color_hex(C_RING);
    ring.center = (lv_point_t){cx, cy};
    ring.radius = 231;
    ring.width = 1;
    ring.start_angle = 0;
    ring.end_angle = 360;
    lv_draw_arc(layer, &ring);
}

static uint8_t opacity(float fraction)
{
    return (uint8_t)(255 * LV_CLAMP(0.0f, fraction, 1.0f));
}

static float smooth01(float t)
{
    t = LV_CLAMP(0.0f, t, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static void create_dragon_ball(lv_obj_t *p)
{
    LV_DRAW_BUF_DEFINE_STATIC(pixels, BALL_SIZE, BALL_SIZE, LV_COLOR_FORMAT_ARGB8888);
    static bool painted;
    lv_obj_t *ball = lv_canvas_create(p);
    lv_obj_remove_flag(ball, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    if (!painted) LV_DRAW_BUF_INIT_STATIC(pixels);
    lv_canvas_set_draw_buf(ball, &pixels);
    lv_obj_align(ball, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_add_flag(ball, LV_OBJ_FLAG_HIDDEN);
    s_ball = ball;
    if (painted) return;

    // 球体分四层径向色带：中心金黄、外圈鲜橙、贴边深焦糖棕、外廓黑绿描边；
    // 先铺内部光晕，再画四颗红星，最后叠球壳表层镜面高光。
    const lv_color_t gold = lv_color_hex(0xFFBE20);
    const lv_color_t amber = lv_color_hex(0xFA8E02);
    const lv_color_t edge = lv_color_hex(0xBE6806);
    const lv_color_t rim = lv_color_hex(0x102E05);
    const lv_color_t halo = lv_color_hex(0xFFF278);
    const lv_color_t specular = lv_color_hex(0xFFFEE8);
    for (int y = 0; y < BALL_SIZE; y++) {
        for (int x = 0; x < BALL_SIZE; x++) {
            // 球右半比左半宽约 1 px（外接 42×40）。
            float dx = x - 22.3f;
            if (dx > 0) dx *= 0.96f;
            float dy = y - 22.5f;
            float radius = sqrtf(dx * dx + dy * dy);
            // 光从左上来，橙带起点右侧 r=13.5、下方 12.5、左上和顶部 15 以上。
            float ux = radius > 0.1f ? dx / radius : 0, uy = radius > 0.1f ? dy / radius : 0;
            float orange_start = 13.5f + 0.5f * fmaxf(0, -ux) - 1.0f * fmaxf(0, uy)
                               + 2.0f * fmaxf(0, -uy) + 1.0f * fmaxf(0, -(ux + uy) * 0.7071f);
            lv_color_t color = lv_color_mix(amber, gold, opacity((radius - orange_start) / 1.5f));
            float edge_r = radius - 0.015f * dy;
            color = lv_color_mix(edge, color, opacity((edge_r - 16.2f) / 2.1f));
            color = lv_color_mix(rim, color, opacity((radius - 18.6f) / 1.1f));

            float hdx = x - 15.5f;
            float hdy = y - 13.1f;
            float u = (hdx - hdy) * 0.7071f;
            float v = (hdx + hdy) * 0.7071f;
            float d_halo = sqrtf((u / 4.4f) * (u / 4.4f) + (v / 3.0f) * (v / 3.0f));
            float glow = smooth01((1.10f - d_halo) / 0.72f);
            color = lv_color_mix(halo, color, opacity(glow * (1.0f - smooth01((radius - 16.5f) / 2.2f))));
            lv_canvas_set_px(ball, x, y, color, opacity(21.4f - radius));
        }
    }

    // 五角星的灰度掩模，四颗星共用，避免三角形拼接处出现抗锯齿接缝。
    // 10×8 掩模：顶尖 2 px 宽，横臂一行半透，身体 6→4 px，两腿外撇。
    static const char star[][11] = {
        "0000220000",
        "0000330000",
        "1222332221",
        "0133333310",
        "0013333100",
        "0013333100",
        "0023113200",
        "0021001200",
    };
    const lv_color_t red = lv_color_hex(0xD81A04);
    for (int row = 0; row < 2; row++) {
        for (int col = 0; col < 2; col++) {
            int left = 12 + 12 * col;
            int top = 14 + 11 * row;
            for (int y = 0; y < 8; y++) {
                for (int x = 0; x < 10; x++) {
                    lv_opa_t coverage = (star[y][x] - '0') * 85;
                    if (!coverage) continue;
                    lv_color32_t base = lv_canvas_get_px(ball, left + x, top + y);
                    lv_color_t color = lv_color_mix(red, lv_color_make(base.red, base.green, base.blue), coverage);
                    lv_canvas_set_px(ball, left + x, top + y, color, LV_OPA_COVER);
                }
            }
        }
    }

    // 表层玻璃镜面高光：画在红星之后，与左上星角自然透叠。
    for (int y = 8; y <= 19; y++) {
        for (int x = 10; x <= 21; x++) {
            float sdx = (x - 16.0f) / 3.4f;
            float sdy = (y - 13.5f) / 3.0f;
            float d = sqrtf(sdx * sdx + sdy * sdy);
            float spec = 0.8f * smooth01((1.05f - d) / 0.65f);
            if (spec <= 0.005f) continue;
            lv_color32_t base = lv_canvas_get_px(ball, x, y);
            // 红星尖从高光里透出来，只被提亮一点。
            if (base.green < 0x80) spec *= 0.25f;
            lv_color_t color = lv_color_mix(specular, lv_color_make(base.red, base.green, base.blue), opacity(spec));
            lv_canvas_set_px(ball, x, y, color, base.alpha);
        }
    }
    painted = true;
}

static void pin_notch_draw(lv_event_t *e)
{
    lv_area_t box;
    lv_obj_get_coords(lv_event_get_target(e), &box);
    lv_layer_t *layer = lv_event_get_layer(e);
    int x = box.x1 + UK_C;
    int y = box.y1 + 313;
    lv_draw_triangle_dsc_t notch;
    lv_draw_triangle_dsc_init(&notch);
    notch.color = lv_color_hex(C_INK);
    notch.p[0] = (lv_point_precise_t){x, y - 1};
    notch.p[1] = (lv_point_precise_t){x - 10, y + 5};
    notch.p[2] = (lv_point_precise_t){x + 10, y + 5};
    lv_draw_triangle(layer, &notch);

    notch.color = lv_color_hex(C_BG);
    notch.p[0] = (lv_point_precise_t){x, y + 1};
    notch.p[1] = (lv_point_precise_t){x - 14, y + 11};
    notch.p[2] = (lv_point_precise_t){x + 14, y + 11};
    lv_draw_triangle(layer, &notch);

    lv_draw_line_dsc_t axis;
    lv_draw_line_dsc_init(&axis);
    axis.color = lv_color_hex(C_AXIS);
    axis.width = 2;
    axis.p1 = (lv_point_precise_t){x, y + 3};
    axis.p2 = (lv_point_precise_t){x, y + 11};
    lv_draw_line(layer, &axis);
}

// 龙珠和定位针（路线由 uk_map 画在网格下面）
static void create_marks(lv_obj_t *p)
{
    create_dragon_ball(p);

    uk_arrow_style_t pin = uk_arrow_default_style;
    pin.root = false;
    pin.arm_k = 0.78f / 55.8744f;   // 末段 0.78（默认杆宽 24 为单位），只剩一个箭头头
    pin.head_width = 0.96f;
    pin.head_length = 1.18f;
    pin.fit_each = true;            // 定位针只有这一个形状，自己撑满框
    // 轻微非零角度使 uk_arrow 采用可缩短的箭杆。
    lv_obj_t *edge = uk_arrow(p, 26, 32, 1);
    uk_arrow_set_style(edge, &pin);
    lv_obj_align(edge, LV_ALIGN_TOP_MID, 0, 290);
    uk_arrow_set(edge, UK_ARW_TURN, 1, C_INK, 0);

    lv_obj_t *pin_core = uk_arrow(p, 20, 28, 1);
    uk_arrow_set_style(pin_core, &pin);
    lv_obj_align(pin_core, LV_ALIGN_TOP_MID, 0, 293);
    uk_arrow_set(pin_core, UK_ARW_TURN, 1, C_WHITE, 0);
    lv_obj_add_event_cb(p, pin_notch_draw, LV_EVENT_DRAW_POST, NULL);
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_CENTER, 0, 0);
    s_mapimg = uk_map(p, &MAP);
    s_dest_have = false;

    lv_obj_t *grid = lv_obj_create(p);
    lv_obj_remove_style_all(grid);
    lv_obj_remove_flag(grid, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(grid, UK_W, UK_W);
    lv_obj_center(grid);
    lv_obj_add_event_cb(grid, grid_draw, LV_EVENT_DRAW_MAIN, NULL);
    s_map = uk_box(p, UK_W, UK_W, 0, 0, 0, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_opa(s_map, LV_OPA_TRANSP, 0);
    create_marks(s_map);

    lv_obj_t *badge = uk_box(p, BADGE_W, BADGE_H, 18, 0x113D20, 0xC1E3B3,
                             LV_ALIGN_TOP_MID, 0, 345);
    s_badge = badge;
    s_badge_arrow = NULL;
    s_badge_dist = uk_label(badge, &font_p5_8, C_BADGE_DIST, LV_ALIGN_TOP_MID, 0, 42);

    s_speed = outlined_label(p, &font_mb_44, 42, 2, 360, 231);
    lv_obj_t *unit = outlined_label(p, &font_cnb_11, 86, 1, 72, 256);
    outlined_text(unit, "km/h");
    s_msg = uk_label(p, &font_cn_24, C_INK, LV_ALIGN_TOP_MID, 0, 205);
    // 告警放在折线内侧的空白区域。
    s_alert = uk_alert(p, &font_cn_24, 181);
    s_hud = uk_map_hud(p, &HUD);
}

// 到达和无导航也走这里。箭头对象只建一次，换方向只改种类和角度
static void badge_arrow_set(uk_arw_t kind, int deg)
{
    if (!s_badge_arrow) {
        s_badge_arrow = uk_arrow(s_badge, BADGE_ARW_W, BADGE_ARW_H, 1);
        lv_obj_align(s_badge_arrow, LV_ALIGN_TOP_MID, 0, 6);
    }
    uk_arrow_set(s_badge_arrow, kind, deg, C_BADGE_ARROW, 0);
}

// 龙珠放到路线终点：终点按地图现在画的位置和朝向换到屏上（同 uk_map.c 的 to_screen），出圆就藏
static void ball_update(const ride_state_t *s, bool nav)
{
    if (!s_dest_have || s->map_seq != s_dest_seq || s->pos_frame != s_dest_frame) {
        const mn_map_t *mp = ride_map_lock();
        s_dest_ok = mp->have_route && mp->route.n > 1 && mp->route.frame == s->pos_frame;
        if (s_dest_ok) {
            int32_t x = mp->route.x0, y = mp->route.y0;
            for (int i = 1; i < mp->route.n; i++) motonav_route_step(&mp->route, i, &x, &y);
            s_dest_x = x;
            s_dest_y = y;
        }
        ride_map_unlock();
        s_dest_have = true;
        s_dest_seq = s->map_seq;
        s_dest_frame = s->pos_frame;
    }
    float cx, cy, hdg;
    bool show = nav && s_dest_ok && uk_map_pose(s_mapimg, &cx, &cy, &hdg);
    if (show) {
        float th = hdg * 3.14159265f / 180.0f, sn = sinf(th), cs = cosf(th);
        float dE = s_dest_x - cx, dN = s_dest_y - cy;
        float sx = CAR_X + (dE * cs - dN * sn) / MAP.m_px, sy = CAR_Y - (dE * sn + dN * cs) / MAP.m_px;
        float rx = sx - UK_C, ry = sy - UK_C;
        show = rx * rx + ry * ry < BALL_R_MAX * BALL_R_MAX;
        if (show) lv_obj_set_pos(s_ball, (int)lroundf(sx) - BALL_SIZE / 2, (int)lroundf(sy) - BALL_SIZE / 2);
    }
    uk_show(s_ball, show);
}

static void update(const ride_state_t *s)
{
    bool nav = s->phone_connected && s->nav_active;
    // 定位针跟着地图：地图画着才显示；龙珠只在导航中
    uk_show(s_map, uk_map_update(s_mapimg, s) != 0);
    uk_map_hud_set(s_hud, s);
    ball_update(s, nav);
    uk_show(s_msg, !nav && !(s->phone_connected && s->cruise));   // 巡航（#z）时由「巡航」胶囊代替
    uk_text(s_msg, s->phone_connected ? "等待导航" : "等待手机连接");
    uk_alert_set(s_alert, uk_nav_stale(s) ? "数据中断" : NULL);

    char speed[12] = "--";
    if (uk_speed_ok(s)) snprintf(speed, sizeof speed, "%d", uk_speed(s));
    outlined_text(s_speed, speed);

    int deg;
    uk_arw_t kind = uk_nav_arrow(s, &deg);
    badge_arrow_set(nav ? kind : UK_ARW_NONE, deg);
    char distance[16] = "--";
    if (nav && s->nav_dist_m >= 0) {
        if (s->nav_dist_m >= 100000) {
            snprintf(distance, sizeof distance, "%dkm", s->nav_dist_m / 1000);
        } else {
            char num[12];
            const char *unit;
            uk_dist(s->nav_dist_m, num, sizeof num, &unit);
            snprintf(distance, sizeof distance, "%s%s", num, unit);
        }
    }
    uk_text(s_badge_dist, "%s", distance);
}

const dial_t dial_moto_radar = {"radar", create, update, NULL, NULL, DIAL_MAIN, .own_stale = true};
