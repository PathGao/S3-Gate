// 三位一体标志（从 moto_pixel.c 抽出来，就绪页原样不变）。所有尺寸按 k/1000 缩放，k = 1000 时和原来逐像素一样。
#include "logo.h"
#include "uk.h"
#include "mode.h"
#include <math.h>

#define LOGO_ARM  0x2563EB
#define LOGO_CAR  0x38BDF8
#define LOGO_BIKE UK_BIKE
#define LOGO_MOTO 0xFF7A1A
#define LOGO_BG   0x000000

static int s_k = 1000;

static int S(int v) { return (int)lroundf(v * s_k / 1000.0f); }
static int W(int v) { int w = S(v); return w < 1 ? 1 : w; }

static void logo_line(lv_layer_t *layer, lv_point_t p, lv_point_t q, int width, uint32_t color)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1.x = p.x;
    d.p1.y = p.y;
    d.p2.x = q.x;
    d.p2.y = q.y;
    d.width = W(width);
    d.color = lv_color_hex(color);
    d.round_start = true;
    d.round_end = true;
    lv_draw_line(layer, &d);
}

static void logo_path(lv_layer_t *layer, int x, int y, const lv_point_t *points,
                      size_t count, int width, uint32_t color)
{
    for (size_t i = 1; i < count; i++) {
        lv_point_t a = {x + S(points[i - 1].x), y + S(points[i - 1].y)};
        lv_point_t b = {x + S(points[i].x), y + S(points[i].y)};
        logo_line(layer, a, b, width, color);
    }
}

// (x, y) 已是画布坐标，r、rim 按比例缩放
static void logo_disk(lv_layer_t *layer, int x, int y, int r, uint32_t color, int rim)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_color = lv_color_hex(color);
    d.bg_opa = rim ? LV_OPA_TRANSP : LV_OPA_COVER;
    d.border_color = d.bg_color;
    d.border_width = rim ? W(rim) : 0;
    r = S(r);
    lv_area_t area = {x - r, y - r, x + r, y + r};
    lv_draw_rect(layer, &d, &area);
}

// 凸多边形用三角扇填充。
static void logo_shape(lv_layer_t *layer, int x, int y, const lv_point_t *points,
                       size_t count, uint32_t color)
{
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color = lv_color_hex(color);
    d.p[0].x = x + S(points[0].x);
    d.p[0].y = y + S(points[0].y);
    for (size_t i = 1; i + 1 < count; i++) {
        d.p[1].x = x + S(points[i].x);
        d.p[1].y = y + S(points[i].y);
        d.p[2].x = x + S(points[i + 1].x);
        d.p[2].y = y + S(points[i + 1].y);
        lv_draw_triangle(layer, &d);
    }
}

static void logo_arms(lv_layer_t *layer, int x, int y)
{
    // 上臂从标志中心向左弯，末端回到正上方。其余两臂只旋转圆心和弧角。
    const float acx = 5 * s_k / 1000.0f, acy = -30 * s_k / 1000.0f;
    const int start = 99, end = 261;
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.radius = S(39);
    d.width = W(18);
    d.rounded = true;
    d.color = lv_color_hex(LOGO_ARM);
    for (int angle = 0; angle < 360; angle += 120) {
        float c = lv_trigo_cos(angle) / 32767.0f;
        float s = lv_trigo_sin(angle) / 32767.0f;
        d.center.x = x + lroundf(acx * c - acy * s);
        d.center.y = y + lroundf(acx * s + acy * c);
        d.start_angle = (start + angle) % 360;
        d.end_angle = (end + angle) % 360;
        lv_draw_arc(layer, &d);
    }
    logo_disk(layer, x, y, 8, LOGO_CAR, 0);
}

static void logo_car(lv_layer_t *layer, int x, int y)
{
    static const lv_point_t roof[] = {{-28, -17}, {-19, -37}, {11, -37}, {30, -17}};
    static const lv_point_t windows[] = {{-21, -19}, {-15, -32}, {9, -32}, {21, -19}};
    static const lv_point_t body[] = {{-29, -13}, {29, -13}};
    logo_path(layer, x, y, body, 2, 19, LOGO_CAR);
    logo_shape(layer, x, y, roof, 4, LOGO_CAR);
    logo_shape(layer, x, y, windows, 4, LOGO_BG);
    logo_line(layer, (lv_point_t){x + S(-3), y + S(-32)}, (lv_point_t){x + S(-3), y + S(-19)}, 4, LOGO_CAR);
    for (int side = -1; side <= 1; side += 2) {
        int wheel_x = x + S(side * 24);
        logo_disk(layer, wheel_x, y + S(-4), 11, LOGO_BG, 0);
        logo_disk(layer, wheel_x, y + S(-4), 8, LOGO_CAR, 4);
    }
}

static void logo_bike(lv_layer_t *layer, int x, int y)
{
    static const lv_point_t frame[] = {{-25, 0}, {-13, -23}, {17, -23}, {-2, 0}, {-25, 0}};
    static const lv_point_t seat_tube[] = {{-2, 0}, {-16, -29}};
    static const lv_point_t fork[] = {{25, 0}, {13, -32}, {20, -35}};
    static const lv_point_t saddle[] = {{-22, -29}, {-10, -29}};
    logo_disk(layer, x + S(-25), y, 13, LOGO_BG, 0);
    logo_disk(layer, x + S(25), y, 13, LOGO_BG, 0);
    logo_disk(layer, x + S(-25), y, 13, LOGO_BIKE, 4);
    logo_disk(layer, x + S(25), y, 13, LOGO_BIKE, 4);
    logo_path(layer, x, y, frame, 5, 5, LOGO_BIKE);
    logo_path(layer, x, y, seat_tube, 2, 5, LOGO_BIKE);
    logo_path(layer, x, y, fork, 3, 5, LOGO_BIKE);
    logo_path(layer, x, y, saddle, 2, 5, LOGO_BIKE);
}

static void logo_moto(lv_layer_t *layer, int x, int y)
{
    static const lv_point_t seat[] = {{-29, -22}, {-9, -22}};
    static const lv_point_t tank[] = {{-6, -24}, {1, -28}, {9, -27}};
    static const lv_point_t motor[] = {{-9, -12}, {5, -12}, {1, -6}};
    static const lv_point_t swingarm[] = {{-25, 0}, {-8, -9}};
    static const lv_point_t fork[] = {{25, 0}, {17, -23}, {16, -38}, {8, -38}};
    logo_disk(layer, x + S(-25), y, 13, LOGO_BG, 0);
    logo_disk(layer, x + S(25), y, 13, LOGO_BG, 0);
    logo_disk(layer, x + S(-25), y, 13, LOGO_MOTO, 6);
    logo_disk(layer, x + S(25), y, 13, LOGO_MOTO, 6);
    logo_path(layer, x, y, swingarm, 2, 6, LOGO_MOTO);
    logo_path(layer, x, y, seat, 2, 7, LOGO_MOTO);
    logo_path(layer, x, y, motor, 3, 8, LOGO_MOTO);
    logo_path(layer, x, y, fork, 4, 5, LOGO_MOTO);
    logo_line(layer, (lv_point_t){x + S(8), y + S(-20)}, (lv_point_t){x + S(17), y + S(-20)}, 5, LOGO_MOTO);
    logo_path(layer, x, y, tank, 3, 13, LOGO_MOTO);
}

void logo_paint(lv_layer_t *layer, int x, int y, int k)
{
    s_k = k;
    logo_arms(layer, x, y);
    logo_car(layer, x, y + S(-64));
    logo_bike(layer, x + S(-59), y + S(58));
    logo_moto(layer, x + S(59), y + S(58));
    s_k = 1000;
}

void logo_icon(int mode, int k, int *dx, int *dy)
{
    // 图标的视觉中心（k = 1000）：汽车画在 (0,-64)、车身向上伸，中心约 (0,-79)；两轮车画在 (±59,58)、车架向上伸，中心约 (±59,46)
    static const int c[RIDE_MODE_COUNT][2] = {{59, 46}, {-59, 46}, {0, -79}};
    int m = mode >= 0 && mode < RIDE_MODE_COUNT ? mode : 0;
    *dx = (int)lroundf(c[m][0] * k / 1000.0f);
    *dy = (int)lroundf(c[m][1] * k / 1000.0f);
}

int logo_hit(int dx, int dy)
{
    // 三条旋臂指向：汽车正上（-90°）、自行车左下（150°）、摩托右下（30°）。取方向夹角最小的
    static const float dir[RIDE_MODE_COUNT][2] = {{0.8660f, 0.5f}, {-0.8660f, 0.5f}, {0, -1}};
    int best = RIDE_MODE_CAR;
    float bd = -2;
    float len = sqrtf((float)dx * dx + (float)dy * dy);
    if (len < 1) return RIDE_MODE_CAR;
    for (int m = 0; m < RIDE_MODE_COUNT; m++) {
        float d = (dx * dir[m][0] + dy * dir[m][1]) / len;
        if (d > bd) {
            bd = d;
            best = m;
        }
    }
    return best;
}
