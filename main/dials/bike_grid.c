// 两套，点一下屏幕切换：0 = 白天八格；1 = 导航时转向横幅加四格（速度 / 距离 / 骑行时间 / 心率，照 07 的几何），
// 没导航时自动回到八格（同 bike_cards，D47 O1）。
// 自行车 · 白天八格
// 移植自 OpenRide 码表固件（GitHub PathGao/openride）八格数据页白天主题（方向 C），320×480 竖屏。
// 两列四行：速度 | 踏频、3 秒功率 | 心率、坡度 | 累计爬升、距离 | 功率平衡，顶部时间 + 电量状态条。
// 竖屏坐标归一到 466（横向偏移 78）：列线 x=231，行线 y=137/246/354，格名到数字 34 px。
// 有区间的格（功率、心率）整格铺区间色，格名旁黑底反白区间标签，格内文字改为近黑。
// 坡度接手机 #CG（climb_view_grade，5 秒没更新是「--」），质量好时整格铺坡度色（bk_grade_rgb），只有 GPS 时灰字不铺色；
// 累计爬升接 #SG（同样 5 秒过期）；功率平衡接功率计（左腿 %）。左下格（OpenRide 是后胎压，ride_state 没有胎压）
// 换成本次骑行距离（trip_km，同 bike_trip：有过车速就显示，用户定 2026-12-08）。
// 功率平衡照 OpenRide 写「左/右」（49/51）；功率计连着但没发平衡时格名暗黄棕（OpenRide 白天 C_WARN_TXT），同 bike_cards。
// 圆屏适配：OpenRide 竖屏左边那根区间侧条改成绕表盘外沿一圈的区间环（bk_ring，D5 用户意见），内容都收在环里；
// 状态条是时间 · 手机点 · 心形 · W · 电量（D5 O2），往下压到圆够宽的地方；格名到数字的距离比竖屏版收紧，
// 四行整体下移让出状态条；格名、单位、数字按每行在环内的可用宽度往里收。
#include "bike.h"
#include "app.h"
#include "climb_view.h"
#include "shift_chip.h"
#include "sys.h"
#include <string.h>

#define INK       0x141414
#define LABEL     0x454B50   // 白格上的格名和单位
#define LINE      0xC6C5BF   // 格线

#define ST_Y    27           // 状态条顶
#define COL_X   231          // 列线，2 px
#define ROW0    52           // 状态条下的 1 px 线
#define ROW1    146          // 行线，2 px。行距 94：最后一行的「49/51」要在环内放得下
#define ROW2    240
#define ROW3    334
#define NAME_DY 7            // 格名字顶离格上沿
#define NUM_DY  34           // 数字标签顶离格上沿（数字字顶约再往下 8 px，格名底到数字顶约 15 px，竖屏版约 30）

#define NUM_SCALE 235        // font_rc_56 等比缩到 235/256 ≈ 92%：数字字高 40 → 37

// 配色 1（07）的几何，画布 px
#define B_TOP    ROW0        // 横幅上沿：状态条下面
#define B_END    (B_TOP + 65) // 横幅下沿 = 第一格上沿
#define C4_P     83          // 四格行距
#define C4_LINE1 (B_END + C4_P)   // 格线 1 px
#define C4_LINE2 (C4_LINE1 + C4_P)
#define C4_LINE3 (C4_LINE2 + C4_P)
#define C4_SCALE 239         // font_rc_72 等比 93%：数字高 47
#define DIST_SCALE 280       // font_rc_40 等比 109%：横幅距离字高 30

static int s_pal;
static int s_layout = -1;  // 现在搭的是哪套：0 八格，1 横幅加四格
static bk_ring_t s_ring;
static lv_obj_t *s_chip;   // 换挡提示条（shift_chip.c），两套版式都有
static lv_obj_t *s_root;
static DIAL_BSS ride_state_t s_last;
static lv_obj_t *s_banner, *s_idle, *s_arrow, *s_dist, *s_unit, *s_action, *s_road_box, *s_road, *s_road_none, *s_road_more;
static lv_obj_t *s_c4[4], *s_hr4_fill, *s_hr4_chip, *s_hr4_name, *s_hr4_unit;
static lv_obj_t *s_clock, *s_phone, *s_heart, *s_watt, *s_batt;
static lv_obj_t *s_speed, *s_cad, *s_pw, *s_hr;
static lv_obj_t *s_pw_fill, *s_hr_fill, *s_pw_chip, *s_hr_chip;
static lv_obj_t *s_pw_name, *s_pw_unit, *s_hr_name, *s_hr_unit;
static lv_obj_t *s_grade, *s_grade_fill, *s_grade_name, *s_grade_unit, *s_asc, *s_bal, *s_bal_name, *s_dist8;

static lv_obj_t *text(lv_obj_t *p, const lv_font_t *f, uint32_t c, lv_align_t a, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, a, x, y);
    lv_label_set_text(l, t);
    return l;
}

// 格名（左对齐，x 是字左边）和单位（右对齐，x1 是字右边）
static lv_obj_t *name_at(lv_obj_t *p, int x, int y, const char *t, uint32_t c)
{
    return text(p, &font_cn_20, c, LV_ALIGN_TOP_LEFT, x, y, t);
}
static lv_obj_t *unit_at(lv_obj_t *p, int x1, int y, const char *t, uint32_t c)
{
    return text(p, &font_cn_20, c, LV_ALIGN_TOP_RIGHT, x1 - UK_W, y, t);
}

// 大数字：中心 cx，字顶附近 y。Roboto Condensed Bold 56 等比 92%，以上沿中点为轴
static lv_obj_t *num_at(lv_obj_t *p, int cx, int y)
{
    lv_obj_t *l = uk_label(p, &font_rc_56, INK, LV_ALIGN_TOP_MID, cx - UK_C, y);
    lv_obj_set_style_transform_pivot_x(l, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(l, 0, 0);
    lv_obj_set_style_transform_scale(l, NUM_SCALE, 0);
    lv_label_set_text(l, "--");
    return l;
}

// 区间标签：黑底圆角，白字 Z1..Z7
static lv_obj_t *chip_at(lv_obj_t *p, int x, int y)
{
    lv_obj_t *c = uk_box(p, 27, 20, 4, INK, 0, LV_ALIGN_TOP_LEFT, x, y);
    uk_label(c, &font_cnb_16, 0xFFFFFF, LV_ALIGN_CENTER, 0, 0);
    return c;
}

static void zone_cell(int z, lv_obj_t *fill, lv_obj_t *chip, lv_obj_t *name, lv_obj_t *unit);

static int text_w(const lv_font_t *f, const char *t)
{
    lv_point_t sz;
    lv_text_get_size(&sz, t, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return sz.x;
}

// 状态条：时间 · 手机点 · 心形（心率带连着）· W（功率计连着）· 电量，居中一簇（两套版式共用，同 bike_cards）
static void status_bar(lv_obj_t *p)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, LV_SIZE_CONTENT, 22);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(o, 7, 0);
    lv_obj_align(o, LV_ALIGN_TOP_MID, 0, ST_Y);
    s_clock = uk_label(o, &font_rcb_20, INK, LV_ALIGN_DEFAULT, 0, 0);
    s_phone = uk_dot(o, 5, BK_D_ERR, LV_ALIGN_DEFAULT, 0, 0);
    // 心形：公共 uk_heart（18×17 小图，不用旋转）
    s_heart = uk_heart(o, BK_D_ERR);
    s_watt = uk_label(o, &font_cnb_20, INK, LV_ALIGN_DEFAULT, 0, 0);
    lv_label_set_text(s_watt, "W");
    // 电量：公共电池图标（外壳 46×21 + 正极帽），框里写数字
    s_batt = uk_batt(o, UK_BATT_LINE, 50, 21, INK, UK_BATT_NO_DIM);
    uk_batt_num(s_batt, &font_rcb_20);
}

// 第 y0..y1 行在环内能用的左右边（留 m）
static int in_l(int y0, int y1, int m) { return UK_C - LV_MIN(bk_in_half(y0), bk_in_half(y1)) + m; }
static int in_r(int y0, int y1, int m) { return UK_C + LV_MIN(bk_in_half(y0), bk_in_half(y1)) - m; }

// 四格的大数字：中心 cx，数字顶 y（font_rc_72 等比 93%，轴心在上沿中点）
static lv_obj_t *num4_at(lv_obj_t *p, int cx, int y)
{
    lv_obj_t *l = uk_label(p, &font_rc_72, INK, LV_ALIGN_TOP_MID, cx - UK_C, y - 2);
    lv_obj_set_style_transform_pivot_x(l, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(l, 2, 0);
    lv_obj_set_style_transform_scale(l, C4_SCALE, 0);
    lv_label_set_text(l, "--");
    return l;
}

// 配色 1：转向横幅加四格（照 07）
static void create_banner(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, BK_D_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);

    // 心率格整格铺区间色
    s_hr4_fill = uk_box(p, UK_W, UK_W - C4_LINE3 - 1, 0, BK_D_BG, 0, LV_ALIGN_TOP_LEFT, 0, C4_LINE3 + 1);

    uk_box(p, UK_W, 1, 0, LINE, 0, LV_ALIGN_TOP_LEFT, 0, C4_LINE1);
    uk_box(p, UK_W, 1, 0, LINE, 0, LV_ALIGN_TOP_LEFT, 0, C4_LINE2);
    uk_box(p, UK_W, 1, 0, LINE, 0, LV_ALIGN_TOP_LEFT, 0, C4_LINE3);

    // 格名左上、单位右上（竖屏 x=10 → 88、右沿 312 → 380，最后一行按环内宽度往里收），字顶离格线 6 px；
    // 格名底到数字顶约 8 px（竖屏版约 14，收紧，四行才放得进横幅和圆底之间）
    static const char *const name4[4] = {"速度", "距离", "骑行时间", "心率"};
    static const char *const unit4[4] = {"km/h", "km", "", "bpm"};
    static const int line4[4] = {B_END, C4_LINE1, C4_LINE2, C4_LINE3};
    for (int i = 0; i < 4; i++) {
        int ty = line4[i] + 6;
        int nx = LV_MAX(87, in_l(ty, ty + 20, 6)), ux1 = LV_MIN(380, in_r(ty, ty + 20, 6));
        lv_obj_t *n = name_at(p, nx, ty, name4[i], LABEL);
        lv_obj_t *u = unit4[i][0] ? unit_at(p, ux1, ty, unit4[i], LABEL) : NULL;
        if (i == 3) {
            s_hr4_name = n;
            s_hr4_unit = u;
            s_hr4_chip = chip_at(p, nx + text_w(&font_cn_20, "心率") + 7, ty + 1);
        }
        s_c4[i] = num4_at(p, 233, ty + 28);
    }

    // 横幅：橙底，黑箭头、黑距离和单位，右边「动作 路名」右对齐到 x=378
    s_banner = uk_box(p, UK_W, B_END - B_TOP, 0, BK_D_ACCENT, 0, LV_ALIGN_TOP_LEFT, 0, B_TOP);
    s_arrow = uk_arrow(p, 39, 44, 1);
    uk_arrow_style_t st = uk_arrow_default_style;
    // OpenRide 的大三角头（宽 32、长 14、杆 6 px）。拐法用共用默认：头宽时共用画法自动放大圆弧半径，掉头放得下头
    st.head_width = 32.0f / 6;
    st.head_length = 14.0f / 6;
    uk_arrow_set_style(s_arrow, &st);
    lv_obj_align(s_arrow, LV_ALIGN_TOP_LEFT, 106, B_TOP + 14);
    s_dist = uk_label(p, &font_rc_40, INK, LV_ALIGN_TOP_LEFT, 161, 0);
    lv_obj_set_style_transform_pivot_x(s_dist, 0, 0);
    lv_obj_set_style_transform_pivot_y(s_dist, 0, 0);
    lv_obj_set_style_transform_scale(s_dist, DIST_SCALE, 0);
    s_unit = uk_label(p, &font_cn_20, INK, LV_ALIGN_TOP_LEFT, 0, 0);
    s_action = uk_label(p, &font_cnb_20, INK, LV_ALIGN_TOP_LEFT, 0, 0);
    s_road_box = lv_obj_create(p);
    lv_obj_remove_style_all(s_road_box);
    lv_obj_remove_flag(s_road_box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    s_road = uk_timg(s_road_box, 0, 0, LV_OPA_COVER);
    lv_obj_set_style_image_recolor(s_road, lv_color_hex(INK), 0);   // 橙底上用黑字，和动作字同色
    s_road_more = uk_box(s_road_box, 24, 30, 0, BK_D_ACCENT, 0, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_label_set_text(uk_label(s_road_more, &font_cnb_20, INK, LV_ALIGN_RIGHT_MID, 0, 0), "...");
    s_road_none = uk_label(p, &font_cnb_20, INK, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_label_set_text(s_road_none, "--");
    s_idle = uk_label(s_banner, &font_cnb_24, INK, LV_ALIGN_CENTER, 0, 0);

    status_bar(p);
}

// 横幅一行：照 bike_cards 的 banner_set，颜色换成白天
static void banner_set(const ride_state_t *s)
{
    int deg;
    uk_arw_t kind = uk_nav_arrow(s, &deg);
    uk_arrow_set(s_arrow, kind, deg, INK, INK);
    char num[12];
    const char *unit = "";
    if (s->nav_dist_m >= 0) uk_dist(s->nav_dist_m, num, sizeof num, &unit);
    else strcpy(num, "--");
    uk_text(s_dist, "%s", num);
    // 数字顶离横幅上沿 10 px（竖屏版 14）：font_rc_40 字顶离标签顶约 8 px，放大后约 9
    lv_obj_set_y(s_dist, B_TOP + 9);
    int dw = text_w(&font_rc_40, num) * DIST_SCALE / 256;
    uk_text(s_unit, "%s", unit);
    int unit_x = 161 + dw + 4;
    int base = B_TOP + 40;   // 横幅一行的基线（竖屏版离上沿 45）
    lv_obj_set_pos(s_unit, unit_x, base - (font_cn_20.line_height - font_cn_20.base_line));
    int left = unit_x + text_w(&font_cn_20, unit) + 6, right = 378;
    int cn_top = base - (font_cnb_20.line_height - font_cnb_20.base_line);

    const char *act = uk_nav_action(s);
    uk_text(s_action, "%s", act);
    int aw = text_w(&font_cnb_20, act), gap = text_w(&font_cnb_20, " ");
    bool road = uk_timg_update(s_road, s);
    uk_show(s_road_box, road);
    uk_show(s_road_none, !road);
    int rw = road ? (lv_obj_get_style_width(s_road, 0) - 4) * BK_ROAD_SCALE / 256 : text_w(&font_cnb_20, "--");
    int room = right - left - aw - gap;
    int show = LV_MIN(rw, LV_MAX(room, 0));
    lv_obj_set_pos(s_action, right - show - gap - aw, cn_top);
    if (road) {
        int rh = lv_obj_get_style_height(s_road, 0) * BK_ROAD_SCALE / 256;
        // uk_timg 按 y=0（屏顶）缩过，这里摆进横幅：以左上角为轴缩到和动作字一样高
        lv_image_set_pivot(s_road, 0, 0);
        lv_image_set_scale(s_road, BK_ROAD_SCALE);
        lv_obj_set_pos(s_road, -2, 0);
        lv_obj_set_size(s_road_box, show, rh);
        // 手机文字图的基线约在图高的 78% 处（Android 字体 ascent ≈ 0.93 字号、图高 ≈ 1.17 字号），按基线对齐，字号变了也对得上
        lv_obj_set_pos(s_road_box, right - show, base - rh * 78 / 100);
        lv_obj_set_height(s_road_more, rh);
        uk_show(s_road_more, rw > show);
    } else {
        lv_obj_set_pos(s_road_none, right - rw, cn_top);
    }
}

static void update_banner(const ride_state_t *s)
{
    bool nav = s->phone_connected && s->nav_active;
    lv_obj_t *nav_parts[] = {s_arrow, s_dist, s_unit, s_action, s_road_box, s_road_none};
    for (unsigned i = 0; i < sizeof nav_parts / sizeof nav_parts[0]; i++) uk_show(nav_parts[i], nav);
    uk_show(s_idle, !nav);
    if (nav) banner_set(s);
    else uk_text(s_idle, s->phone_connected ? "等待导航" : "手机未连接");

    // 距离、骑行时间：有过车速（轮速传感器或手机）就在累加（ble.c），同 bike_trip
    bool trip = s->csc_connected || uk_speed_ok(s) || s->ride_s > 0 || s->trip_km > 0;
    bk_kmh(s_c4[0], uk_speed_ok(s), s->speed_kmh);
    bk_km(s_c4[1], trip, s->trip_km);
    bk_dur(s_c4[2], trip, s->ride_s);
    uk_text(s_c4[3], s->has_hr ? "%d" : "--", s->hr_bpm);
    zone_cell(bk_zone(s->has_hr, s->hr_zone), s_hr4_fill, s_hr4_chip, s_hr4_name, s_hr4_unit);
}

// 一格的格名、单位：格上沿 top，左右边 x0..x1，按这一行在环内的宽度往里收
static lv_obj_t *head_at(lv_obj_t *p, int x0, int x1, int top, const char *name, const char *unit, lv_obj_t **unit_out)
{
    int ty = top + NAME_DY;
    lv_obj_t *n = name_at(p, LV_MAX(x0, in_l(ty, ty + 20, 6)), ty, name, LABEL);
    lv_obj_t *u = unit_at(p, LV_MIN(x1, in_r(ty, ty + 20, 6)), ty, unit, LABEL);
    if (unit_out) *unit_out = u;
    return n;
}

// 一格的大数字：水平居中在这一格数字底边那行的环内可用宽度里
static lv_obj_t *cell_num(lv_obj_t *p, int col, int top)
{
    int ybot = top + NUM_DY + 8 + 37;   // 数字字底
    int cx = col == 0 ? (LV_MAX(78, in_l(ybot, ybot, 4)) + COL_X) / 2 : (COL_X + 2 + LV_MIN(388, in_r(ybot, ybot, 4))) / 2;
    return num_at(p, cx, top + NUM_DY);
}

static void create(lv_obj_t *p)
{
    s_root = p;
    s_layout = s_pal == 1 && s_last.phone_connected && s_last.nav_active;
    if (s_layout == 1) {
        create_banner(p);
        bk_ring_create(&s_ring, p, LINE);
        s_chip = shift_chip_create(p, 10);
        return;
    }
    uk_box(p, UK_W, UK_W, 0, BK_D_BG, 0, LV_ALIGN_TOP_LEFT, 0, 0);

    // 区间色块：整格（圆屏上横向铺到圆边，外沿被区间环盖住）
    s_pw_fill = uk_box(p, COL_X, ROW2 - ROW1 - 2, 0, BK_D_BG, 0, LV_ALIGN_TOP_LEFT, 0, ROW1 + 2);
    s_hr_fill = uk_box(p, UK_W - COL_X - 2, ROW2 - ROW1 - 2, 0, BK_D_BG, 0, LV_ALIGN_TOP_LEFT, COL_X + 2, ROW1 + 2);
    // 坡度格铺坡度色（同 bike_climb 的坡度格）
    s_grade_fill = uk_box(p, COL_X, ROW3 - ROW2 - 2, 0, BK_D_BG, 0, LV_ALIGN_TOP_LEFT, 0, ROW2 + 2);

    // 格线
    uk_box(p, UK_W, 1, 0, LINE, 0, LV_ALIGN_TOP_LEFT, 0, ROW0);
    uk_box(p, UK_W, 2, 0, LINE, 0, LV_ALIGN_TOP_LEFT, 0, ROW1);
    uk_box(p, UK_W, 2, 0, LINE, 0, LV_ALIGN_TOP_LEFT, 0, ROW2);
    uk_box(p, UK_W, 2, 0, LINE, 0, LV_ALIGN_TOP_LEFT, 0, ROW3);
    uk_box(p, 2, UK_W - ROW0 - 1, 0, LINE, 0, LV_ALIGN_TOP_LEFT, COL_X, ROW0 + 1);

    status_bar(p);

    // 第一行：速度 | 踏频
    head_at(p, 86, 222, ROW0 + 1, "速度", "km/h", NULL);
    head_at(p, 243, 378, ROW0 + 1, "踏频", "rpm", NULL);
    s_speed = cell_num(p, 0, ROW0 + 1);
    s_cad = cell_num(p, 1, ROW0 + 1);

    // 第二行：3 秒功率 | 心率，有区间时整格铺色、格名旁黑底区间标签
    s_pw_name = head_at(p, 86, 222, ROW1 + 2, "3秒功率", "W", &s_pw_unit);
    s_pw_chip = chip_at(p, 167, ROW1 + 2 + NAME_DY + 3);
    s_hr_name = head_at(p, 243, 378, ROW1 + 2, "心率", "bpm", &s_hr_unit);
    s_hr_chip = chip_at(p, 291, ROW1 + 2 + NAME_DY + 3);
    s_pw = cell_num(p, 0, ROW1 + 2);
    s_hr = cell_num(p, 1, ROW1 + 2);

    // 第三行：坡度 | 累计爬升（手机 #CG / #SG）
    s_grade_name = head_at(p, 86, 222, ROW2 + 2, "坡度", "%", &s_grade_unit);
    head_at(p, 243, 378, ROW2 + 2, "累计爬升", "m", NULL);
    s_grade = cell_num(p, 0, ROW2 + 2);
    s_asc = cell_num(p, 1, ROW2 + 2);

    // 第四行：距离（本次骑行）| 功率平衡（功率计，左/右 %）
    head_at(p, 86, 222, ROW3 + 2, "距离", "km", NULL);
    s_bal_name = head_at(p, 243, 378, ROW3 + 2, "功率平衡", "%", NULL);
    s_dist8 = cell_num(p, 0, ROW3 + 2);
    s_bal = cell_num(p, 1, ROW3 + 2);

    bk_ring_create(&s_ring, p, LINE);
    s_chip = shift_chip_create(p, 10);
}

// 一个有区间的格：铺色、标签、文字颜色
static void zone_cell(int z, lv_obj_t *fill, lv_obj_t *chip, lv_obj_t *name, lv_obj_t *unit)
{
    uk_bg(fill, z ? bk_zone_rgb[z] : BK_D_BG);
    uk_show(chip, z);
    if (z) uk_text(lv_obj_get_child(chip, 0), "Z%d", z);
    uk_color(name, z ? INK : LABEL);
    uk_color(unit, z ? INK : LABEL);
}

static void update(const ride_state_t *s)
{
    s_last = *s;
    // 配色 1：导航开始、结束时在横幅四格和八格之间换（重搭一遍）
    int want = s_pal == 1 && s->phone_connected && s->nav_active;
    if (want != s_layout) {
        lv_obj_clean(s_root);
        create(s_root);
    }
    shift_chip_update(s_chip, s);
    bk_ring_set(&s_ring, s);
    struct tm now;
    if (sys_clock(&now)) uk_text(s_clock, "%d:%02d", now.tm_hour, now.tm_min);
    else uk_text(s_clock, "--:--");
    uk_bg(s_phone, s->phone_connected ? BK_D_OK : BK_D_ERR);
    uk_show(s_heart, s->has_hr);
    uk_show(s_watt, s->has_power);
    uk_batt_set(s_batt, s->sys_batt ? s->sys_batt_pct : -1);
    if (s_layout == 1) {
        update_banner(s);
        return;
    }

    bk_kmh(s_speed, uk_speed_ok(s), s->speed_kmh);
    uk_text(s_cad, s->csc_connected ? "%d" : "--", (int)s->cadence_rpm);

    // 没有功率计时显示骑行模型的估算功率，格名换成「估算功率」（docs/phone-app-design.md 5.5.3）
    bool est = !s->has_power && s->model_on && s->pwr_est && !isnan(s->power_est_w);
    int pz = s->has_power ? bk_zone(true, s->power_zone) : bk_zone(est, s->zone), hz = bk_zone(s->has_hr, s->hr_zone);
    if (s->has_power) uk_text(s_pw, "%d", s->power_w);
    else if (est) uk_text(s_pw, "%d", (int)lroundf(s->power_est_w));
    else uk_text(s_pw, "--");
    const char *pw_name = est ? "估算功率" : "3秒功率";
    if (strcmp(lv_label_get_text(s_pw_name), pw_name) != 0) {
        lv_label_set_text(s_pw_name, pw_name);
        // 区间标签跟在格名后；「估算功率」长一点，标签离格名 5 px，离右边的单位 W 约 7 px
        lv_obj_set_x(s_pw_chip, lv_obj_get_style_x(s_pw_name, 0) + text_w(&font_cn_20, pw_name) + (est ? 5 : 7));
    }
    uk_text(s_hr, s->has_hr ? "%d" : "--", s->hr_bpm);
    zone_cell(pz, s_pw_fill, s_pw_chip, s_pw_name, s_pw_unit);
    zone_cell(hz, s_hr_fill, s_hr_chip, s_hr_name, s_hr_unit);

    // 坡度：取整数 %；质量 2（气压计）整格铺色，质量 1（只有 GPS，粗略）灰字不铺色（docs/free-climb.md E11）
    float g = climb_view_grade(s, uk_now_ms);
    bool gok = !isnan(g), fine = gok && s->grade_q >= 2;
    if (gok) uk_text(s_grade, "%d", (int)lroundf(g));
    else uk_text(s_grade, "--");
    uk_color(s_grade, gok && !fine ? LABEL : INK);
    uk_bg(s_grade_fill, fine ? bk_grade_rgb(g) : BK_D_BG);
    uk_color(s_grade_name, fine ? INK : LABEL);
    uk_color(s_grade_unit, fine ? INK : LABEL);
    // 累计爬升：#SG 5 秒没更新或手机给 -1 时「--」
    bool asc = s->gps_ms > 0 && uk_now_ms - s->gps_ms <= S3_STALE_MS && s->asc_m >= 0;
    uk_text(s_asc, asc ? "%d" : "--", s->asc_m);
    // 功率平衡：左/右；功率计连着却没发平衡，格名换暗黄棕（OpenRide「源在但没数据」，同 bike_cards 夜间的黄）
    bk_bal(s_bal, s);
    bk_km(s_dist8, s->csc_connected || uk_speed_ok(s) || s->ride_s > 0 || s->trip_km > 0, s->trip_km);
    uk_color(s_bal_name, s->has_power && !s->power_bal ? BK_D_WARN_TXT : LABEL);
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

const dial_t dial_bike_grid = {"grid", create, update, NULL, tap, DIAL_MAIN, &s_pal, 2};
