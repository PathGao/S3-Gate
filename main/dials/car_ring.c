#include "uk.h"
#include "app.h"
#include <math.h>
#include <stdlib.h>

#define NUM_FONT font_cnb_14
#define ALT_FONT font_num_64
#define ALT_X -9
#define ALT_Y 2
#define ALT_SCALE(o) uk_scale(o, 230)
#define ALT_MAX_W 112   // 海拔数字缩放后的最大宽度
#define UNIT_FONT font_cnb_16

static void uk_scale(lv_obj_t *o, int s)
{
    lv_obj_set_style_transform_scale(o, s, 0);
    lv_obj_set_style_transform_pivot_x(o, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(o, LV_PCT(50), 0);
}

#define FACE_Y 4
#define WHITE 0xF6F4F3
#define BG 0x080204
#define BAND_DARK 0xB0000C
// Reference heading: the photo shows 163°, so compass north sits at 270 - 163 = 107° on screen.
#define REF_HDG 163

static lv_obj_t *ticks, *heading, *altitude, *marks[8], *dirs[4];
static lv_obj_t *s_unit;     // 「米」跟着海拔数字的宽度走
static int32_t s_dash_w;     // 「--」时海拔标签的宽度（未缩放），版面按它定
static int north = 270 - REF_HDG;   // screen angle of compass 0°; the card turns, heading stays at the top
static const char *const directions[] = {"北", "东北", "东", "东南", "南", "西南", "西", "西北"};
static const char *const cardinal[] = {"北", "东", "南", "西"};

static float radians(float degrees)
{
    return degrees * (3.14159265f / 180);
}

static void radial_tick(lv_layer_t *layer, int x, int y, int angle, int r, int len,
                        int width, uint32_t color, bool round)
{
    float dx = cosf(radians(angle)), dy = sinf(radians(angle));
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.p1 = (lv_point_precise_t){x + lroundf((r - len) * dx), y + lroundf((r - len) * dy)};
    line.p2 = (lv_point_precise_t){x + lroundf(r * dx), y + lroundf(r * dy)};
    line.width = width;
    line.round_start = line.round_end = round;
    line.color = lv_color_hex(color);
    lv_draw_line(layer, &line);
}

static int screen_angle(int compass)
{
    return ((north + compass) % 360 + 360) % 360;
}

// North marker: a notched navigation dart just inside the band, tip pointing out at compass north.
static void draw_dart(lv_layer_t *layer, float x, float y)
{
    float a = radians(north), ux = cosf(a), uy = sinf(a), vx = -uy, vy = ux;
    float r_tip = 104, r_back = 78, r_notch = 82, half = 12.5f;
    lv_point_precise_t tip = {x + r_tip * ux, y + r_tip * uy};
    lv_point_precise_t notch = {x + r_notch * ux, y + r_notch * uy};
    lv_point_precise_t left = {x + r_back * ux + half * vx, y + r_back * uy + half * vy};
    lv_point_precise_t right = {x + r_back * ux - half * vx, y + r_back * uy - half * vy};
    lv_draw_triangle_dsc_t t;
    lv_draw_triangle_dsc_init(&t);
    t.color = lv_color_hex(WHITE);
    t.p[0] = tip, t.p[1] = left, t.p[2] = right;
    lv_draw_triangle(layer, &t);
    // Cut the notch with the background colour; two half-triangles leave an anti-aliased seam.
    t.color = lv_color_hex(BG);
    t.p[0] = left, t.p[1] = notch, t.p[2] = right;
    lv_draw_triangle(layer, &t);
}

static void draw_ticks(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t area;
    lv_obj_get_coords(obj, &area);
    int x = area.x1 + UK_C, y = area.y1 + UK_C + FACE_Y;

    for (int c = 0; c < 360; c += 2) {
        int offset = c % 90, sa = screen_angle(c);
        // Gaps: around the four letters, under the yellow arc, and beside the fixed top mark.
        if (offset <= 6 || offset >= 84 || sa <= 23 || sa >= 337 || abs(sa - 270) <= 2)
            continue;
        bool major = c % 10 == 0;
        radial_tick(layer, x, y, sa, 162, major ? 14 : 5, major ? 3 : 1,
                    major ? WHITE : 0xBDB5B8, false);
    }
    // Fixed heading mark at the top; a cardinal letter there marks it instead, so they never overlap.
    int top = ((270 - north) % 90 + 90) % 90;
    if (top > 6 && top < 84)
        radial_tick(layer, x, y, 270, 159, 7, 6, WHITE, true);

    for (int c = 0; c < 360; c += 3)
        radial_tick(layer, x, y, screen_angle(c), 134, 27, 1, 0xE62237, false);
    // Dark band ticks every 10°, left out where a number sits.
    for (int c = 0; c < 360; c += 10) {
        if (c % 30 == 0 && c % 90 != 0) continue;
        radial_tick(layer, x, y, screen_angle(c), 125, 12, 2, BAND_DARK, false);
    }
    draw_dart(layer, x, y);
}

// Outer glow ring, sampled from the photo every 10° from 170° to 430° (70°):
// red, green, blue, inner and outer radius. It fades out at both ends and sinks
// slightly toward the lower right.
static const uint8_t rim_table[][5] = {
    {20, 0, 6, 203, 205},    {47, 2, 7, 202, 205},    {74, 5, 14, 203, 206},
    {119, 0, 18, 204, 208},  {157, 0, 11, 203, 209},  {175, 0, 15, 204, 210},
    {187, 0, 5, 205, 210},   {195, 0, 8, 204, 210},   {203, 0, 3, 205, 211},
    {215, 0, 10, 205, 211},  {231, 0, 12, 206, 212},  {220, 0, 13, 206, 212},
    {205, 0, 9, 206, 212},   {203, 0, 7, 205, 212},   {205, 0, 16, 206, 212},
    {223, 0, 13, 205, 211},  {240, 0, 28, 204, 210},  {234, 2, 30, 203, 210},
    {239, 0, 23, 204, 209},  {238, 0, 24, 203, 208},  {238, 0, 24, 202, 206},
    {209, 0, 13, 201, 204},  {182, 0, 27, 200, 203},  {161, 0, 30, 200, 203},
    {93, 0, 30, 198, 201},   {40, 0, 12, 197, 199},   {12, 0, 4, 196, 197},
};

static void draw_rim(lv_event_t *e)
{
    lv_obj_t *obj = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t area;
    lv_obj_get_coords(obj, &area);
    lv_draw_arc_dsc_t arc;
    lv_draw_arc_dsc_init(&arc);
    arc.center = (lv_point_t){area.x1 + UK_C, area.y1 + UK_C + FACE_Y};
    int n = sizeof rim_table / sizeof rim_table[0];
    for (int a = 0; a < (n - 1) * 10; a += 2) {
        const uint8_t *p = rim_table[a / 10], *q = rim_table[a / 10 + 1];
        float t = (a % 10) / 10.0f;
        uint8_t v[5];
        for (int i = 0; i < 5; ++i) v[i] = lroundf(p[i] + (q[i] - p[i]) * t);
        arc.color = lv_color_make(v[0], v[1], v[2]);
        arc.radius = v[4];
        arc.width = v[4] - v[3] + 1;
        arc.start_angle = (170 + a) % 360;
        arc.end_angle = (170 + a + 3) % 360;
        lv_draw_arc(layer, &arc);
    }
}

static lv_obj_t *fixed_arc(lv_obj_t *p, int r, int w, int a, int sweep, int y, uint32_t color)
{
    lv_obj_t *arc = uk_arc(p, r, w, a, sweep, color, color);
    lv_obj_align(arc, LV_ALIGN_CENTER, 0, y);
    return arc;
}

// Text on the card reads with its top toward the rim, like the reference.
static void place_mark(lv_obj_t *label, int angle, int radius)
{
    lv_obj_align(label, LV_ALIGN_CENTER, lroundf(radius * cosf(radians(angle))),
                 FACE_Y + lroundf(radius * sinf(radians(angle))));
    lv_obj_set_style_transform_rotation(label, ((angle + 90) % 360) * 10, 0);
}

static lv_obj_t *card_label(lv_obj_t *p, const char *text, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_CENTER, 0, 0);
    lv_label_set_text(label, text);
    lv_obj_set_style_transform_pivot_x(label, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(label, LV_PCT(50), 0);
    return label;
}

static void place_card(void)
{
    static const int numbered[] = {30, 60, 120, 150, 210, 240, 300, 330};
    for (int i = 0; i < 8; ++i)
        place_mark(marks[i], screen_angle(numbered[i]), 120);
    for (int i = 0; i < 4; ++i)
        place_mark(dirs[i], screen_angle(90 * i), 152);
    lv_obj_invalidate(ticks);
}

static void create(lv_obj_t *p)
{
    uk_bg(p, BG);
    lv_obj_t *rim = uk_box(p, 466, 466, 0, 0, 0, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_opa(rim, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(rim, draw_rim, LV_EVENT_DRAW_MAIN, NULL);
    fixed_arc(p, 135, 30, 0, 360, FACE_Y, 0xED2338);
    fixed_arc(p, 135, 1, 0, 360, FACE_Y, 0xF74657);
    fixed_arc(p, 106, 1, 0, 360, FACE_Y, 0xFA4154);
    for (int r = 110; r < 135; r += 4)
        fixed_arc(p, r, 1, 0, 360, FACE_Y, 0xE72034);

    ticks = uk_box(p, 466, 466, 0, 0, 0, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_opa(ticks, LV_OPA_TRANSP, 0);
    lv_obj_add_event_cb(ticks, draw_ticks, LV_EVENT_DRAW_MAIN, NULL);

    static const char *const numbers[] = {"30", "60", "120", "150", "210", "240", "300", "330"};
    for (int i = 0; i < 8; ++i)
        marks[i] = card_label(p, numbers[i], &NUM_FONT, BAND_DARK);
    for (int i = 0; i < 4; ++i)
        dirs[i] = card_label(p, cardinal[i], &font_cnb_24, i == 0 ? 0xEA3450 : WHITE);

    // The reference arc is a fixed accent with no matching ride_state field; it sits over 西 as in the photo.
    lv_obj_t *sector = fixed_arc(p, 162, 12, 338, 44, FACE_Y + 2, 0xF7D12A);
    lv_obj_set_style_arc_rounded(sector, true, LV_PART_MAIN);

    lv_obj_t *title = uk_label(p, &font_cnb_24, WHITE, LV_ALIGN_CENTER, -1, -36);
    lv_label_set_text(title, "海拔");
    uk_scale(title, 236);
    altitude = uk_label(p, &ALT_FONT, WHITE, LV_ALIGN_CENTER, ALT_X, ALT_Y);
    lv_label_set_text(altitude, "--");
    ALT_SCALE(altitude);
    lv_obj_update_layout(altitude);
    s_dash_w = lv_obj_get_width(altitude);
    lv_obj_t *unit = s_unit = uk_label(p, &UNIT_FONT, WHITE, LV_ALIGN_CENTER, 25, 13);
    lv_label_set_text(unit, "米");
    uk_scale(unit, 282);
    heading = uk_label(p, &font_cnb_24, WHITE, LV_ALIGN_CENTER, 1, 51);
    place_card();
}

// Cardinal names only within ±11.25° of the axis; the rest of each quadrant is the
// intercardinal, so 163° reads 东南 as in the reference.
static const char *direction_name(int degrees)
{
    int sector = ((degrees * 4 + 45) / 90) % 16;   // 16 sectors of 22.5°
    if (sector % 4 == 0) return directions[sector / 2];
    return directions[(sector / 4) * 2 + 1];
}

static void update(const ride_state_t *s)
{
    // 海拔：手机 GPS（#SG），5 秒没更新是「--」
    if (uk_gps_ok(s) && s->alt_ok) uk_text(altitude, "%d", (int)lroundf(s->alt_m));
    else uk_text(altitude, "--");
    // 数字居中不动，「米」跟着数字右边缘走。指北镖在半径 78 以外绕圈，数字缩放后最宽 ALT_MAX_W，
    // 四位数（1000 m 以上）超了就再缩小，不碰镖
    lv_obj_update_layout(altitude);
    int32_t w = lv_obj_get_width(altitude), sc = w * 230 / 256 > ALT_MAX_W ? ALT_MAX_W * 256 / w : 230;
    lv_obj_set_style_transform_scale(altitude, sc, 0);
    lv_obj_align(s_unit, LV_ALIGN_CENTER, 25 + (w * sc / 256 - s_dash_w * 230 / 256) / 2, 13);

    int hdg = REF_HDG;
    if (s->phone_connected && s->pos_ok) {
        hdg = (s->pos_hdg % 360 + 360) % 360;
        uk_text(heading, "%s %d°", direction_name(hdg), hdg);
    } else {
        uk_text(heading, "-- --°");
    }
    if (270 - hdg != north) {
        north = 270 - hdg;
        place_card();
    }
}

const dial_t dial_car_ring = {"ring", create, update, NULL, NULL, DIAL_MAIN};
