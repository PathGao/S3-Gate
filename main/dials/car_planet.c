// 汽车 · 行星轨道：黑底红环，点状外圈，中心一颗行星，斜椭圆轨道上两颗对称的卫星。
// 静止画面，不做动画。上方弧形字写日期，下方写时间和车速，轨道旁小标签写水温。
#include <math.h>
#include <string.h>
#include <time.h>
#include "uk.h"
#include "app.h"
#include "sys.h"

#define BG       0x050508
#define RING     0xCD0537
#define RING_GLOW 0x5C0219
#define DOTS     0xA0A0A0
#define ORBIT    0xD7D7D7
#define PLANET   0xFAFAFC
#define TXT      0xF2F2F2

enum {
    RING_R = 226, RING_W = 7,
    DOT_R = 167, DOT_N = 100,
    ORB_CX = 233, ORB_CY = 227, ORB_A = 90, ORB_B = 52, ORB_W = 4,
    PLANET_R = 14, ORB_N = 48,   // 轨道折线段数：点是整数坐标，段太短接缝会抖
};
#define ORB_TILT (-30.7f)

static lv_obj_t *s_temp;
static lv_point_precise_t s_orbit[ORB_N + 1];

static lv_obj_t *label_at(lv_obj_t *p, const lv_font_t *font, uint32_t color,
                          int x, int y, const char *text)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(label, text);
    return label;
}

static void planet(lv_obj_t *p, int x, int y)
{
    lv_obj_t *o = uk_dot(p, PLANET_R, PLANET, LV_ALIGN_TOP_LEFT, x - PLANET_R, y - PLANET_R);
    lv_obj_set_style_shadow_width(o, 14, 0);
    lv_obj_set_style_shadow_color(o, lv_color_hex(PLANET), 0);
    lv_obj_set_style_shadow_opa(o, LV_OPA_30, 0);
}

// 弧形字：逐字摆在一段圆弧上并转正。字弧比外圈平（半径约 200，圆心不在屏幕中心），
// 上方字向上拱、下方字向下弯。lv_arclabel 在这套字体上字间距不匀，所以自己摆。
typedef struct { lv_obj_t *box; int cy, r; bool top; char txt[40]; } arc_text_t;
static arc_text_t s_date, s_time;

static uint32_t utf8_next(const char *t, int *i)
{
    uint8_t c = (uint8_t)t[*i];
    uint32_t cp;
    int n;
    if (c < 0x80) { cp = c; n = 1; }
    else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; n = 2; }
    else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; n = 3; }
    else { cp = c & 0x07; n = 4; }
    for (int k = 1; k < n && t[*i + k]; k++) cp = (cp << 6) | ((uint8_t)t[*i + k] & 0x3F);
    *i += n;
    return cp;
}

static void arc_text_init(lv_obj_t *p, arc_text_t *a, int mid_y, int r, bool top)
{
    a->box = lv_obj_create(p);
    lv_obj_remove_style_all(a->box);
    lv_obj_set_size(a->box, UK_W, UK_W);
    lv_obj_remove_flag(a->box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    a->r = r;
    a->top = top;
    a->cy = top ? mid_y + r : mid_y - r;
    a->txt[0] = '\0';
}

static void arc_text_set(arc_text_t *a, const char *text)
{
    if (strcmp(a->txt, text) == 0) return;
    snprintf(a->txt, sizeof a->txt, "%s", text);
    lv_obj_clean(a->box);
    const lv_font_t *f = &font_cnb_16;
    int total = 0;
    for (int i = 0; text[i];) {
        uint32_t c = utf8_next(text, &i), next = 0;
        int j = i;
        if (text[j]) next = utf8_next(text, &j);
        total += lv_font_get_glyph_width(f, c, next);
    }
    int pos = -total / 2;
    for (int i = 0; text[i];) {
        int from = i;
        uint32_t c = utf8_next(text, &i), next = 0;
        int j = i;
        if (text[j]) next = utf8_next(text, &j);
        int w = lv_font_get_glyph_width(f, c, next);
        float s = pos + w / 2.0f, ang = s / a->r;   // 弧长换弧度，0 在正上（或正下）
        pos += w;
        if (c == ' ') continue;
        char one[5] = {0};
        memcpy(one, text + from, (size_t)(i - from) < 4 ? (size_t)(i - from) : 4);
        float x = UK_C + a->r * sinf(ang);
        float y = a->top ? a->cy - a->r * cosf(ang) : a->cy + a->r * cosf(ang);
        lv_obj_t *l = uk_label(a->box, f, TXT, LV_ALIGN_TOP_LEFT, 0, 0);
        lv_label_set_text(l, one);
        lv_obj_update_layout(l);
        int lw = lv_obj_get_width(l), lh = lv_obj_get_height(l);
        lv_obj_set_pos(l, (int)lroundf(x) - lw / 2, (int)lroundf(y) - lh / 2);
        lv_obj_set_style_transform_pivot_x(l, lw / 2, 0);
        lv_obj_set_style_transform_pivot_y(l, lh / 2, 0);
        int deg10 = (int)lroundf(ang * 1800.0f / 3.14159265f);
        lv_obj_set_style_transform_rotation(l, a->top ? deg10 : -deg10, 0);
    }
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, BG, 0, LV_ALIGN_CENTER, 0, 0);
    // 红环：暗红宽光晕上压一条亮红芯
    lv_obj_t *glow = uk_arc(p, RING_R + 5, RING_W + 10, 0, 360, RING_GLOW, RING_GLOW);
    lv_obj_set_style_arc_rounded(glow, false, LV_PART_MAIN);
    lv_obj_t *ring = uk_arc(p, RING_R, RING_W, 0, 360, RING, RING);
    lv_obj_set_style_arc_rounded(ring, false, LV_PART_MAIN);

    for (int i = 0; i < DOT_N; i++) {
        float a = i * 2.0f * 3.14159265f / DOT_N;
        int x = UK_C + (int)lroundf(DOT_R * cosf(a)), y = UK_C - 1 + (int)lroundf(DOT_R * sinf(a));
        uk_box(p, 5, 5, LV_RADIUS_CIRCLE, DOTS, 0, LV_ALIGN_TOP_LEFT, x - 2, y - 2);
    }

    float t = ORB_TILT * 3.14159265f / 180.0f, ct = cosf(t), st = sinf(t);
    for (int i = 0; i <= ORB_N; i++) {
        float a = i * 2.0f * 3.14159265f / ORB_N;
        float u = ORB_A * cosf(a), v = ORB_B * sinf(a);
        s_orbit[i].x = (int)lroundf(ORB_CX + u * ct - v * st);
        s_orbit[i].y = (int)lroundf(ORB_CY + u * st + v * ct);
    }
    lv_obj_t *orbit = lv_line_create(p);
    lv_line_set_points(orbit, s_orbit, ORB_N + 1);
    lv_obj_set_style_line_width(orbit, ORB_W, 0);
    lv_obj_set_style_line_color(orbit, lv_color_hex(ORBIT), 0);
    lv_obj_set_style_line_rounded(orbit, true, 0);

    planet(p, 234, 227);
    planet(p, 270, 163);
    planet(p, 197, 291);

    s_temp = label_at(p, &font_cnb_12, TXT, 301, 282, "--");
    arc_text_init(p, &s_date, 84, 200, true);
    arc_text_init(p, &s_time, 380, 200, false);
}

static void update(const ride_state_t *s)
{
    static const char *const wd[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
    static const char *const mo[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                     "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    struct tm now;
    char date[32], line[40], spd[12];
    bool clock = sys_clock(&now);
    if (clock) snprintf(date, sizeof date, "%s %02d %s", wd[now.tm_wday % 7], now.tm_mday % 100, mo[now.tm_mon % 12]);
    else snprintf(date, sizeof date, "--");
    if (uk_speed_ok(s)) snprintf(spd, sizeof spd, "%d", uk_speed(s) % 1000);
    else snprintf(spd, sizeof spd, "--");
    if (clock) snprintf(line, sizeof line, "%02d:%02d · %s km/h", now.tm_hour % 24, now.tm_min % 60, spd);
    else snprintf(line, sizeof line, "--:-- · %s km/h", spd);
    arc_text_set(&s_date, date);
    arc_text_set(&s_time, line);
    if (s->obd_connected) uk_text(s_temp, "%d°C", s->coolant_c);
    else uk_text(s_temp, "--");
}

const dial_t dial_car_planet = {"planet", create, update, NULL, NULL, DIAL_MAIN};
