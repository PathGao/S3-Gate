// 汽车 · JDM 转子。两套配色，点一下屏幕切换：0 = 深色，1 = 浅色（左白右深蓝）。
#include "uk.h"
#include "app.h"
#include <math.h>
static lv_obj_t *s_gear;


#define ROT_X 161
#define ROT_Y (238 + s_dy)
#define RPM_START 104
#define RPM_MAX 9000

#define C_BG 0x030303
#define C_WHITE 0xF5F0FC
#define C_TICK 0x69F6FF
#define C_RED 0xFF5363

// 配色：0 深色，1 浅色。PC(深, 浅) 按当前配色取值
static int s_pal, s_dy;   // s_dy：浅色版左半转速表和转子整体下移（16 里比 15 低约 12 px）
#define PC(a, b) (s_pal ? (b) : (a))
#define C_NAVY 0x161848   // 浅色版右半深蓝
#define C_PAPER 0xF8EDF5  // 浅色版左半白（略带粉）

static lv_obj_t *s_root, *s_glow, *s_minor, *s_speed, *s_temp, *s_volt, *s_batt;
static int s_lit = -1;
static DIAL_BSS ride_state_t s_last;

static lv_obj_t *stage(lv_obj_t *p, int cx, int cy, int size)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, size, size);
    lv_obj_set_pos(o, cx - size / 2, cy - size / 2);
    return o;
}

static lv_obj_t *label_at(lv_obj_t *p, const lv_font_t *font, uint32_t color,
                          int x, int y, const char *text)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(label, text);
    return label;
}

static void scale_label(lv_obj_t *label, int scale)
{
    lv_obj_set_style_transform_pivot_x(label, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(label, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(label, scale, 0);
}

static void draw_divider(lv_obj_t *p)
{
    static const lv_point_precise_t points[] = {
        {265, 26}, {265, 183}, {251, 209}, {251, 270}, {263, 291}, {263, 441},
    };
    lv_obj_t *line = lv_line_create(p);
    lv_obj_remove_style_all(line);
    lv_obj_remove_flag(line, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(line, UK_W, UK_W);
    lv_line_set_points(line, points, sizeof points / sizeof points[0]);
    lv_obj_set_style_line_width(line, 2, 0);
    lv_obj_set_style_line_color(line, lv_color_hex(PC(0x969EF4, C_NAVY)), 0);
}

// 小刻度每 200 rpm 一根，转速到哪根就点亮到哪根（亮青），其余为蓝
static void set_minor(int lit)
{
    if (lit == s_lit) return;
    s_lit = lit;
    lv_obj_clean(s_minor);
    uk_ticks(s_minor, 124, RPM_START, 140, 34, 0, 8, 8, 2, 2,
             PC(0x72D8FF, 0x9AA6DC), PC(0x72D8FF, 0x9AA6DC), lit, PC(0x5886E2, 0xDCD2DC));
}

static void create_rpm(lv_obj_t *p)
{
    lv_obj_t *rpm = stage(p, ROT_X, ROT_Y, 286);
    if (s_pal == 0) uk_arc(rpm, 135, 9, 40, 267, 0x1A1250, 0);
    // 当前转速处的一团青色辉光，update 里按转速挪位置
    s_glow = stage(rpm, 143, 143, 64);
    for (int r = 31; r > 0; r -= 3)
        lv_obj_set_style_bg_opa(uk_dot(s_glow, r, PC(0x7CD0EA, 0xB8C4F0), LV_ALIGN_CENTER, 0, 0), PC(30, 18), 0);
    s_minor = stage(rpm, 143, 143, 286);
    set_minor(0);
    uk_ticks(rpm, 124, RPM_START, 123, 6, 1, 14, 14, PC(4, 3), PC(4, 3),
             PC(C_TICK, 0x4A66C8), PC(C_TICK, 0x4A66C8), -1, 0);
    uk_ticks(rpm, 125, 248, 41, 1, 1, PC(9, 14), PC(9, 14), PC(2, 3), PC(2, 3),
             PC(C_RED, 0xA82844), PC(C_RED, 0xA82844), -1, 0);

    static const char *const low[] = {"0", "1", "2", "3", "4", "5", "6"};
    static const char *const high[] = {"7", "8", "9"};
    lv_obj_t *nums = stage(rpm, 143, 141, 286);   // 字形基线偏低，整体上移 2 px
    uk_ring_labels(nums, 101, RPM_START, 123, low, 7, &font_mxb_16, PC(C_WHITE, 0x6E6070));
    uk_ring_labels(nums, 104, 248, 41, high, 3, &font_mxb_16, PC(C_RED, 0xD8203E));
}

enum { ROTOR_R = 60, ROTOR_SIDE = 104 };

static const lv_point_t rotor_vertices[] = {{46, 39}, {-55, 20}, {12, -60}};

static void draw_rotor_fill(lv_event_t *event)
{
    lv_obj_t *obj = lv_event_get_target(event);
    lv_area_t area;
    lv_obj_get_coords(obj, &area);
    lv_layer_t *layer = lv_event_get_layer(event);
    int cx = area.x1 + ROTOR_R + 2;
    int cy = area.y1 + ROTOR_R + 2;

    lv_draw_line_dsc_t span;
    lv_draw_line_dsc_init(&span);
    span.width = 1;
    // 勒洛三角形是三个等半径圆盘的交集。逐行取交集可避免填面拼缝。
    for (int y = -ROTOR_R - 1; y <= ROTOR_R; y++) {
        int left = -ROTOR_R, right = ROTOR_R;
        for (int i = 0; i < 3; i++) {
            int dy = y - rotor_vertices[i].y;
            int dx2 = ROTOR_SIDE * ROTOR_SIDE - dy * dy;
            if (dx2 < 0) {
                right = left - 1;
                break;
            }
            int dx = (int)sqrtf(dx2);
            int lo = rotor_vertices[i].x - dx;
            int hi = rotor_vertices[i].x + dx;
            if (lo > left) left = lo;
            if (hi < right) right = hi;
        }
        if (left > right) continue;
        // 左深蓝到右下浅青：t = (x + 0.35y + 45) / 95，逐 3 px 一段（t 放大 10000 倍）
        for (int x0 = left; x0 <= right; x0 += 3) {
            int x1 = x0 + 2 < right ? x0 + 2 : right;
            int t = (x0 + 1) * 100 + y * 35 + 4500;
            if (t < 0) t = 0;
            if (t > 9500) t = 9500;
            // 三段色。深色：深蓝 #0E1E8C → 中蓝 #2A78C2（t=0.4）→ 浅青 #98CCDC
            // 浅色：浅蓝紫 #8890EC → 蓝紫 #6A70E5 → 深一点的蓝 #4A5CD8
            static const uint8_t stop[2][3][3] = {
                {{0x0E, 0x1E, 0x8C}, {0x2A, 0x78, 0xC2}, {0x98, 0xCC, 0xDC}},
                {{0x88, 0x90, 0xEC}, {0x6A, 0x70, 0xE5}, {0x4A, 0x5C, 0xD8}},
            };
            const uint8_t(*c)[3] = stop[s_pal];
            if (t < 3800)
                span.color = lv_color_make(c[0][0] + (c[1][0] - c[0][0]) * t / 3800, c[0][1] + (c[1][1] - c[0][1]) * t / 3800,
                                           c[0][2] + (c[1][2] - c[0][2]) * t / 3800);
            else
                span.color = lv_color_make(c[1][0] + (c[2][0] - c[1][0]) * (t - 3800) / 5700,
                                           c[1][1] + (c[2][1] - c[1][1]) * (t - 3800) / 5700,
                                           c[1][2] + (c[2][2] - c[1][2]) * (t - 3800) / 5700);
            span.p1 = (lv_point_precise_t){cx + x0, cy + y};
            span.p2 = (lv_point_precise_t){cx + x1 + 1, cy + y};
            lv_draw_line(layer, &span);
        }
    }
}

static void create_rotor(lv_obj_t *p)
{
    lv_obj_t *rot = stage(p, ROT_X + 1, ROT_Y + 1, 320);
    if (s_pal == 0) {
        uk_dot(rot, 92, C_BG, LV_ALIGN_CENTER, 0, 0);
        uk_arc(rot, 93, 2, 0, 360, 0x3438A0, 0);
        uk_arc(stage(rot, 156, 159, 144), 71, 2, 0, 360, 0x1C1E4A, 0);   // 这圈略偏左上
        uk_dot(rot, 64, 0x10040A, LV_ALIGN_CENTER, 0, 0);
        uk_dot(rot, 59, 0x26030E, LV_ALIGN_CENTER, 0, 0);
        uk_dot(rot, 55, 0x45041A, LV_ALIGN_CENTER, 0, 0);
        uk_dot(rot, 51, 0x640A24, LV_ALIGN_CENTER, 0, 0);
    } else {
        // 浅色：淡紫边的大圆，里面由外到内越来越粉
        static const uint32_t pink[] = {0xF2DCE8, 0xF4D0DA, 0xF6C4CC, 0xF8B8C2, 0xF8B0B8};
        uk_dot(rot, 92, pink[0], LV_ALIGN_CENTER, 0, 0);
        uk_arc(rot, 93, 2, 0, 360, 0xD8C2E2, 0);
        for (int i = 1; i < 5; i++) uk_dot(rot, 92 - i * 10, pink[i], LV_ALIGN_CENTER, 0, 0);
    }

    lv_obj_t *fill = stage(rot, 160, 160, 2 * ROTOR_R + 4);
    lv_obj_add_event_cb(fill, draw_rotor_fill, LV_EVENT_DRAW_MAIN, NULL);
    for (int i = 0; i < 3; i++) {
        int axis = 42 + 120 * i;
        int x = rotor_vertices[i].x;
        int y = rotor_vertices[i].y;
        lv_obj_t *side = stage(rot, 160 + x, 160 + y, 212);
        uk_arc(side, 106, PC(3, 2), axis + 150, 60, PC(0x57E4FF, 0x2A2A68), 0);
    }
    for (int i = 0; i < 3; i++)
        uk_dot(rot, 5, PC(0xFFCB70, 0xEE1810), LV_ALIGN_CENTER, rotor_vertices[i].x, rotor_vertices[i].y);
    uk_dot(rot, 28, PC(0x050862, 0x1E2050), LV_ALIGN_CENTER, 0, 0);
    uk_arc(rot, 32, 3, 0, 360, PC(0xC5DEFF, 0xF4F0FA), 0);
    uk_ticks(rot, 27, 0, 360, 24, 0, 7, 7, 2, 2, C_WHITE, C_WHITE, -1, 0);
    uk_dot(rot, 17, PC(0xE6F4FF, 0xF4F0FA), LV_ALIGN_CENTER, 0, 0);
    uk_dot(rot, 14, PC(0x88B8DE, 0x6A74E2), LV_ALIGN_CENTER, 0, 0);
    if (s_pal) uk_dot(rot, 9, 0xF4F0FA, LV_ALIGN_CENTER, 0, 0);   // 16：红芯外一圈细白
    uk_dot(rot, 7, PC(0xFFCB70, 0xEE1810), LV_ALIGN_CENTER, 0, 0);
}

// 浅色版：分线右边的深蓝。整屏先铺白，转速表和转子画完后再逐行盖深蓝，
// 分线左边的白是唯一一层，右边不会有白边或圆盘描边漏出来。
// 分线：x=265（y<183）→ 斜到 251（y=209）→ 竖直到 y=270 → 斜到 263（y=291）→ 263 到底。
static float paper_edge(float y)
{
    if (y < 183) return 265;
    if (y < 209) return 265 - 14 * (y - 183) / 26;
    if (y < 270) return 251;
    if (y < 291) return 251 + 12 * (y - 270) / 21;
    return 263;
}

static void draw_navy(lv_event_t *e)
{
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    lv_draw_fill_dsc_t d;
    lv_draw_fill_dsc_init(&d);
    d.color = lv_color_hex(C_NAVY);
    for (int y = 0; y < UK_W; y++) {
        float x = paper_edge(y + 0.5f);
        int xi = (int)x;
        int cov = (int)((x - xi) * 255);   // 分线所在那一格：白占的比例，其余盖深蓝
        lv_area_t row = {a.x1 + xi, a.y1 + y, a.x1 + UK_W - 1, a.y1 + y};
        if (cov) {
            lv_area_t edge = {row.x1, row.y1, row.x1, row.y1};
            d.opa = 255 - cov;
            lv_draw_fill(lv_event_get_layer(e), &d, &edge);
            row.x1++;
        }
        d.opa = LV_OPA_COVER;
        lv_draw_fill(lv_event_get_layer(e), &d, &row);
    }
}

static void build(lv_obj_t *p)
{
    s_root = p;
    s_dy = PC(0, 12);
    s_lit = -1;
    if (s_pal == 0) {
        uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_CENTER, 0, 0);
        // 左半屏深蓝底：围着转子的竖长圆，分线右侧仍是黑
        uk_box(p, 282, 314, LV_RADIUS_CIRCLE, 0x040424, 0, LV_ALIGN_TOP_LEFT, 22, 80);
        uk_box(p, UK_W - 266, UK_W, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 266, 0);
        uk_box(p, 20, UK_W - 291, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 264, 291);
        uk_box(p, 20, 80, 0, C_BG, 0, LV_ALIGN_TOP_LEFT, 252, 205);
    } else {
        // 整屏铺白，深蓝在转子之后盖上（见 draw_navy）
        uk_box(p, UK_W, UK_W, 0, C_PAPER, 0, LV_ALIGN_CENTER, 0, 0);
    }
    create_rpm(p);
    create_rotor(p);
    if (s_pal == 0) draw_divider(p);
    else lv_obj_add_event_cb(stage(p, UK_C, UK_C, UK_W), draw_navy, LV_EVENT_DRAW_MAIN, NULL);

    if (s_pal == 0) {   // 16 里没有标题条和页点
        uk_box(p, 268, 46, 23, 0x090619, 0x24204D, LV_ALIGN_CENTER, -3, -135);
        label_at(p, &font_mxb_20, C_WHITE, 206, 96, "JDM");
        scale_label(label_at(p, &font_cnb_24, C_WHITE, 252, 95, "转子"), 230);
        for (int i = 0; i < 9; i++)
            uk_dot(p, i == 4 ? 4 : 3, i == 4 ? C_WHITE : 0xA8AEE0,
                   LV_ALIGN_CENTER, 182 + i * 12 - UK_C, 114 - UK_C);
    }

    uk_arc(p, 206, 4, 322, 17, PC(0xE4DCFA, 0xDADAF8), 0);
    uk_arc(p, 207, 7, 24, 16, PC(0x5C0A10, C_NAVY), 0);
    uk_arc(p, 205, PC(3, 5), 24, 16, PC(0xFF6A66, 0xE0202E), 0);
    if (s_pal == 0)
        uk_ticks(p, 159, 336, 60, 10, 0, 24, 24, 3, 3, 0x080618, 0x080618, -1, 0);
    else   // 16 里这排是看得见的蓝灰粗条
        uk_ticks(p, 163, 334, 57, 10, 0, 28, 28, 6, 6, 0x3A428A, 0x3A428A, -1, 0);

    s_speed = label_at(p, &font_mb_70, C_WHITE, 334, 154, "--");
    // mxb_16 的 KM/H 字母高 11（要 10，+10%）超标，仍用 cnb_14
    lv_obj_t *unit = label_at(p, &font_cnb_14, C_WHITE, 332, 198, "KM/H");
    lv_obj_set_style_text_letter_space(unit, 1, 0);
    if (s_pal == 0) uk_box(p, 85, 33, 4, 0xF27844, 0, LV_ALIGN_CENTER, 295 - UK_C, 231 - UK_C);
    else uk_box(p, 87, 33, 4, 0xF01010, 0, LV_ALIGN_TOP_LEFT, 251, 231 - 16);   // 左边紧贴分线
    s_gear = label_at(p, &font_mb_28, C_WHITE, 294, 231, "--");   // 档位
    s_temp = label_at(p, &font_mb_28, C_WHITE, 372, 231, "--");
    scale_label(s_temp, 230);

    lv_obj_t *pill = uk_box(p, 193, 33, 17, PC(0x090619, 0xF8F0F8), PC(0x24204D, 0xE8DCEA), LV_ALIGN_CENTER, PC(-5, 17), PC(168, 183));
    uk_dot(pill, 3, PC(0x72F49F, 0x3CC878), LV_ALIGN_LEFT_MID, 19, 0);
    lv_obj_t *status = uk_label(pill, &font_cnb_16, PC(C_WHITE, 0x8C7894), LV_ALIGN_LEFT_MID, 43, 1);
    lv_label_set_text(status, "实时");
    uk_box(pill, 1, 12, 0, PC(0x52547D, 0xD8CCDA), 0, LV_ALIGN_LEFT_MID, 96, 0);
    // 汽车蓄电池（公共画法）：顶上两根极柱，电量按电瓶电压
    s_batt = uk_batt(pill, UK_BATT_LINE | UK_BATT_POSTS, 17, 14, PC(0x4CF2A4, 0x2CB860), UK_BATT_NO_DIM);
    lv_obj_align(s_batt, LV_ALIGN_LEFT_MID, 102, 1);
    // 电压：窄而极粗、字距紧，墨宽约 46 px，用 Roboto Condensed Black
    s_volt = uk_label(pill, &font_rcbk_20, PC(C_WHITE, 0x473953), LV_ALIGN_LEFT_MID, 121, 0);
}

static void create(lv_obj_t *p)
{
    build(p);
}

static void update(const ride_state_t *s)
{
    // 档位：P R N D 或手动挡 1–9，没有数据「--」
    if (s->gear) uk_text(s_gear, "%c", s->gear);
    else uk_text(s_gear, "--");
    // OBD 各项按自己的 has_ 标志显示：车不支持的那项「--」，转速刻度不亮
    bool obd = s->obd_connected, has_bv = obd && s->has_batt_v;
    uk_batt_set(s_batt, uk_batt_pct_12v(has_bv, s->batt_v));
    s_last = *s;
    if (uk_speed_ok(s)) uk_text(s_speed, "%d", uk_speed(s));
    else uk_text(s_speed, "--");

    int rpm = obd && s->has_rpm ? s->rpm : -1;
    if (rpm > RPM_MAX) rpm = RPM_MAX;
    set_minor(rpm < 0 ? 0 : rpm / 200 + 1);
    uk_show(s_glow, rpm > 0 && s_pal == 0);   // 浅色版没有辉光
    if (rpm > 0) {
        float a = (RPM_START + rpm * 20.5f / 1000) * 3.14159265f / 180;
        lv_obj_align(s_glow, LV_ALIGN_CENTER, (int)lroundf(104 * cosf(a)), (int)lroundf(104 * sinf(a)));
    }

    if (obd && s->has_coolant) uk_text(s_temp, "%d°", s->coolant_c);
    else uk_text(s_temp, "--");
    if (has_bv) uk_text(s_volt, "%.1fV", s->batt_v);
    else uk_text(s_volt, "--");
}

static void tap(int x, int y)
{
    (void)x;
    (void)y;
    s_pal ^= 1;
    lv_obj_clean(s_root);
    build(s_root);
    update(&s_last);
}

const dial_t dial_car_rotor = {"rotor", create, update, NULL, tap, DIAL_MAIN, &s_pal, 2};
