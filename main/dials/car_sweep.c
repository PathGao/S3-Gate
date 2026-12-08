// 汽车 · 刻度车速：0–240 刻度、中间车速、底部 E–F 油量弧。
// 三套配色，点一下屏幕依次切换：0 = 白刻度，1 = 蓝色夜间，2 = 绿环（0–160 刻度，薄荷绿内环和模式胶囊）。
#include <math.h>
#include "uk.h"
#include "app.h"
static lv_obj_t *s_range;

// 整张盘关于第 233 列像素（屏幕竖中线）左右对称：刻度、数字、内弧、油量弧都以 x=233 为轴，
// 速度刻度 0 和最大值对称地落在 270° 两侧（120 / 80 正好在正上方），油量弧 1/2 正好在正下方。
enum {
    CX = 233,
    SCALE_Y = 229,
    SPEED_SWEEP = 220,
    SPEED_START = 270 - SPEED_SWEEP / 2,   // 160°
    FUEL_Y = 237,
    FUEL_R = 201,
    FUEL_START = 44,
    FUEL_END = 136,                       // 中点 90°，正下方
    PAL_N = 3,
};

typedef struct {
    int max, n_label, fine_n, fine_w, inner_w, major_len;
    uint32_t bg, fine, tick, tick_major, ink, inner, speed;
    uint32_t fuel_track, fuel, mark_e, mark, mark_half, mark_f;
    uint32_t e_txt, f_txt, half_txt, range;
    bool big_speed, pill;            // 配色 2：粗体大车速、车速下方的模式胶囊
    uint32_t pill_bg, pill_txt;
    uint32_t bg_low;                 // 非 0：背景从上往下渐变到这个颜色
    bool icon_fill;                  // 电池图标实心
    bool no_icon;                    // 续航前不画电池图标（配色 1）
} pal_t;

static const pal_t PAL[PAL_N] = {
    {240, 7, 120, 1, 3, 19, 0x090D12, 0x262A31, 0x939099, 0xB4AFB8, 0x9F99A5, 0x2B2F34, 0xF9DDFC,
     0x14191C, 0x288264, 0x693A49, 0x888C8E, 0xA8AEB1, 0xAAAEB3,
     0x85858D, 0x83888A, 0x7F8185, 0x425D55, false, false, 0, 0, 0, false, false},
    {240, 7, 120, 1, 3, 19, 0x050C2C, 0x0C1430, 0xD8E8F8, 0xE8F4FF, 0xEEF6FF, 0x606886, 0xF4F8FF,
     0x0A1A2A, 0x40F4D2, 0xC0285A, 0xD0F0F0, 0xE0F8F8, 0xEEF6FF,
     0x7A1448, 0xEEF2FC, 0xE6F0F8, 0x4ECCAC, false, false, 0, 0, 0x020518, false, true},
    {160, 9, 80, 2, 5, 22, 0x0E0C0C, 0xD8D4D6, 0xE8E4E6, 0xF4F0F2, 0xF4F0F4, 0xCCF6E4, 0xF8F4F6,
     0xE0D2DA, 0xC8F6E2, 0x9C868C, 0xE8E4E6, 0xF0EEEC, 0xF6F0F4,
     0xF0EAE8, 0xF0ECEE, 0xF0EEEC, 0xB0EED0, true, true, 0xA8F8DE, 0x78C8A8, 0, true, false},
};

static int s_pal;
static lv_obj_t *s_root, *s_speed, *s_fuel, *s_pill;
static DIAL_BSS ride_state_t s_last;

static lv_obj_t *label(lv_obj_t *p, const lv_font_t *font, uint32_t color,
                       int x, int y, const char *text)
{
    lv_obj_t *obj = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(obj, text);
    return obj;
}

static lv_obj_t *arc_at(lv_obj_t *p, int x, int y, int r, int w, int start, int sweep,
                        uint32_t track, uint32_t fill)
{
    lv_obj_t *obj = uk_arc(p, r, w, start, sweep, track, fill);
    lv_obj_align(obj, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_obj_set_style_arc_rounded(obj, false, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(obj, false, LV_PART_INDICATOR);
    return obj;
}

/*
 * 刻度和油量刻画成预先算好的 A8 小图（每像素一个透明度），不用 lv_draw_line。
 * 原因：固件 LV_USE_FLOAT=0，lv_draw_line 的端点只收整数像素，左右对称的两根刻度
 * 各自取整的方向不同，长短、角度、粗细都会差半个到一个像素，整圈看起来就歪了。
 * 这里按浮点几何对每个像素算覆盖率，像素坐标以第 233 列为轴，左右两边算出来的图严格镜像。
 * 换配色时重算一次，之后每帧只贴图，颜色贴图时用 recolor 上。
 */
enum { K_FINE, K_MINOR, K_MAJOR, K_E, K_MARK, K_HALF, K_F };

typedef struct {
    lv_image_dsc_t dsc;
    int16_t x, y;
    uint8_t kind;
} spr_t;

#define N_SPR (121 + 25 + 5)
static DIAL_BSS spr_t s_spr[N_SPR];
static int s_nspr;

static float cover(float d)   // d = 到边缘的有符号距离（里面为正），按 1 px 宽过渡
{
    float c = d + 0.5f;
    return c < 0 ? 0 : c > 1 ? 1 : c;
}

static void make_spr(float cx, float cy, float deg, float r0, float r1, float w, uint8_t kind)
{
    if (s_nspr >= N_SPR) return;
    spr_t *s = &s_spr[s_nspr];
    float a = deg * (3.14159265f / 180.0f), dx = cosf(a), dy = sinf(a), h = w / 2;
    float minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
    float ex[2] = {r0, r1};
    for (int i = 0; i < 2; i++)
        for (int j = -1; j <= 1; j += 2) {
            float px = cx + ex[i] * dx - j * h * dy, py = cy + ex[i] * dy + j * h * dx;
            minx = fminf(minx, px); maxx = fmaxf(maxx, px);
            miny = fminf(miny, py); maxy = fmaxf(maxy, py);
        }
    int x0 = (int)floorf(minx) - 1, y0 = (int)floorf(miny) - 1;
    int W = (int)ceilf(maxx) + 2 - x0, H = (int)ceilf(maxy) + 2 - y0;
    uint8_t *px = lv_malloc((size_t)W * H);
    if (!px) return;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            // 像素中心就是整数坐标：第 233 列的中心在 x=233，左右镜像的像素到轴的距离相同
            float qx = x0 + x - cx, qy = y0 + y - cy;
            float u = qx * dx + qy * dy, v = -qx * dy + qy * dx;
            float c = cover(h - fabsf(v)) * cover(fminf(u - r0, r1 - u));
            px[y * W + x] = (uint8_t)lroundf(c * 255);
        }
    s->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s->dsc.header.cf = LV_COLOR_FORMAT_A8;
    s->dsc.header.w = W;
    s->dsc.header.h = H;
    s->dsc.header.stride = W;
    s->dsc.data_size = (uint32_t)W * H;
    s->dsc.data = px;
    s->x = x0;
    s->y = y0;
    s->kind = kind;
    s_nspr++;
}

static void sprites_free(void)
{
    for (int i = 0; i < s_nspr; i++) lv_free((void *)s_spr[i].dsc.data);
    s_nspr = 0;
}

static void sprites_init(const pal_t *P)
{
    sprites_free();
    // 外圈暗细刻度 r 197–207；白刻度 r 191 往里，整十短、每二十长
    for (int i = 0; i <= P->fine_n; i++)
        make_spr(CX, SCALE_Y, SPEED_START + (float)SPEED_SWEEP * i / P->fine_n, 197, 207, P->fine_w, K_FINE);
    int n = P->max / 10;
    for (int i = 0; i <= n; i++) {
        bool major = i % 2 == 0;
        make_spr(CX, SCALE_Y, SPEED_START + (float)SPEED_SWEEP * i / n, 191 - (major ? P->major_len : 8), 191,
                 major ? 5 : 3, major ? K_MAJOR : K_MINOR);
    }
    // 油量弧上的五个刻：E、1/4、1/2、3/4、F，左右对称，1/2 正下方
    static const struct { float deg, r0, r1, w; uint8_t kind; } fuel[] = {
        {136, 181, 200, 6, K_E}, {113, 179, 198, 3, K_MARK}, {90, 178, 200, 4, K_HALF},
        {67, 179, 198, 3, K_MARK}, {44, 181, 200, 4, K_F},
    };
    for (unsigned i = 0; i < sizeof fuel / sizeof fuel[0]; i++)
        make_spr(CX, FUEL_Y, fuel[i].deg, fuel[i].r0, fuel[i].r1, fuel[i].w, fuel[i].kind);
}

static void sprites_draw(lv_event_t *e)
{
    const pal_t *P = &PAL[s_pal];
    bool fuel = lv_event_get_user_data(e) != NULL;
    lv_area_t b;
    lv_obj_get_coords(lv_event_get_target(e), &b);
    lv_layer_t *layer = lv_event_get_layer(e);
    for (int i = 0; i < s_nspr; i++) {
        const spr_t *s = &s_spr[i];
        if ((s->kind >= K_E) != fuel) continue;
        uint32_t c = s->kind == K_FINE ? P->fine : s->kind == K_MINOR ? P->tick : s->kind == K_MAJOR ? P->tick_major
                   : s->kind == K_E ? P->mark_e : s->kind == K_HALF ? P->mark_half : s->kind == K_F ? P->mark_f : P->mark;
        lv_draw_image_dsc_t d;
        lv_draw_image_dsc_init(&d);
        d.src = &s->dsc;
        d.recolor = lv_color_hex(c);
        d.recolor_opa = LV_OPA_COVER;
        lv_area_t a = {b.x1 + s->x, b.y1 + s->y, b.x1 + s->x + s->dsc.header.w - 1,
                       b.y1 + s->y + s->dsc.header.h - 1};
        lv_draw_image(layer, &d, &a);
    }
}

static void sprites_obj(lv_obj_t *p, bool fuel)
{
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, UK_W, UK_W);
    lv_obj_center(o);
    lv_obj_add_event_cb(o, sprites_draw, LV_EVENT_DRAW_MAIN, fuel ? (void *)1 : NULL);
}

static void create_speed_scale(lv_obj_t *p, const pal_t *P)
{
    sprites_obj(p, false);
    // 数字左右成对，墨迹中心关于 x=233 对称、同一对同一高度（位置按两侧取平均）
    static const struct {
        int x, y;
        const char *text;
    } numbers[] = {
        {CX - 140, 282, "0"}, {CX - 140, 184, "40"}, {CX - 91, 110, "80"},
        {CX, 75, "120"}, {CX + 91, 110, "160"}, {CX + 140, 184, "200"}, {CX + 140, 282, "240"},
    }, numbers160[] = {   // 配色 2：每 20 一个数字
        {CX - 143, 285, "0"}, {CX - 148, 212, "20"}, {CX - 122, 141, "40"}, {CX - 69, 93, "60"}, {CX, 77, "80"},
        {CX + 69, 93, "100"}, {CX + 122, 141, "120"}, {CX + 149, 212, "140"}, {CX + 143, 285, "160"},
    };
    for (int i = 0; i < P->n_label; i++) {
        if (P->max == 160)
            label(p, &font_rcb_30, P->ink, numbers160[i].x, numbers160[i].y, numbers160[i].text);
        else
            label(p, &font_rcb_30, P->ink, numbers[i].x, numbers[i].y, numbers[i].text);
    }
}

static void create_fuel_gauge(lv_obj_t *p, const pal_t *P)
{
    s_fuel = arc_at(p, CX, FUEL_Y, FUEL_R, 10, FUEL_START, FUEL_END - FUEL_START,
                    P->fuel_track, P->fuel);
    lv_arc_set_mode(s_fuel, LV_ARC_MODE_REVERSE);
    sprites_obj(p, true);
    label(p, &font_mb_20, P->e_txt, CX - 121, 350, "E");
    label(p, &font_mb_20, P->f_txt, CX + 120, 350, "F");
    // The reference slash is only as tall as the digits, so it is drawn as a line.
    label(p, &font_mb_20, P->half_txt, CX - 9, 397, "1");   // 「1/2」整组墨迹 220–247，居中在 x=233
    label(p, &font_mb_20, P->half_txt, CX + 10, 397, "2");
    static const lv_point_precise_t slash[] = {{CX - 3, 403}, {CX + 1, 390}};
    lv_obj_t *bar = lv_line_create(p);
    lv_obj_set_style_line_width(bar, 2, 0);
    lv_obj_set_style_line_color(bar, lv_color_hex(P->half_txt), 0);
    lv_line_set_points(bar, slash, 2);

    // 续航一组（电池图标 + 数字 + km）放进一个自动宽度的弹性行，整组水平居中在 x=233：
    // 数字从「--」变成两位、三位时，行宽跟着变，左右留白始终相等
    lv_obj_t *row = lv_obj_create(p);
    lv_obj_remove_style_all(row);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 5, 0);   // 图标右边到数字墨迹空 7 px，和原来一样
    lv_obj_align(row, LV_ALIGN_CENTER, 0, 356 - UK_C);
    if (!P->no_icon) {
        // 续航图标：汽车蓄电池（公共画法）+ 里面的「- +」。这是标志不是电量：实心配色画满，其他空壳
        uint32_t glyph = P->icon_fill ? P->bg : P->range;
        lv_obj_t *icon = lv_obj_create(row);
        lv_obj_remove_style_all(icon);
        lv_obj_remove_flag(icon, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(icon, 25, 22);
        lv_obj_t *battery = uk_batt(icon, UK_BATT_LINE | UK_BATT_POSTS, 25, 22, P->range, UK_BATT_NO_DIM);
        lv_obj_align(battery, LV_ALIGN_TOP_LEFT, 0, 0);
        uk_batt_set(battery, P->icon_fill ? 100 : -1);
        // 外壳 25×18（顶上 4 px 是极柱），内框相对图标 x 3–21、y 7–18。「-」「+」都是 6 px 宽、2 px 粗，
        // 排成 2 空 + 6 + 3 空 + 6 + 2 空，左右对称；「+」的竖杆落在横杆正中，四个臂一样长
        uk_box(icon, 6, 2, 0, glyph, 0, LV_ALIGN_TOP_LEFT, 5, 12);
        uk_box(icon, 6, 2, 0, glyph, 0, LV_ALIGN_TOP_LEFT, 14, 12);
        uk_box(icon, 2, 6, 0, glyph, 0, LV_ALIGN_TOP_LEFT, 16, 10);
    }
    s_range = uk_numunit(row, &font_mb_28, &font_cnb_24, P->range, P->range, LV_ALIGN_DEFAULT, 0, 0);
    lv_obj_set_style_pad_column(s_range, 5, 0);
    uk_numunit_set(s_range, "--", "km");
}

static void build(lv_obj_t *p)
{
    const pal_t *P = &PAL[s_pal];
    s_root = p;
    s_pill = NULL;
    sprites_init(P);
    uk_bg(p, P->bg);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_grad_dir(p, P->bg_low ? LV_GRAD_DIR_VER : LV_GRAD_DIR_NONE, 0);
    if (P->bg_low) lv_obj_set_style_bg_grad_color(p, lv_color_hex(P->bg_low), 0);
    create_speed_scale(p, P);
    arc_at(p, CX, 228, 108, P->inner_w, 270 - 115, 230, P->inner, 0);   // 内弧中点在正上方
    if (P->big_speed) {
        // 配色 2：粗体车速，7 是平顶（Liberation Sans Bold 84 放大 110%，数字高约 69）
        s_speed = label(p, &font_sbd_84, P->speed, CX, 228, "--");
        lv_obj_set_style_transform_pivot_x(s_speed, lv_pct(50), 0);
        lv_obj_set_style_transform_pivot_y(s_speed, lv_pct(50), 0);
        lv_obj_set_style_transform_scale(s_speed, 281, 0);
    } else {
        s_speed = label(p, &font_num_96, P->speed, CX + 1, 223, "--");   // 「88」「--」墨迹中心都落在 233–234
        // Uniform 110% scale brings Montserrat Medium 96 to the reference glyph height.
        lv_obj_set_style_transform_pivot_x(s_speed, lv_pct(50), 0);
        lv_obj_set_style_transform_pivot_y(s_speed, lv_pct(50), 0);
        lv_obj_set_style_transform_scale(s_speed, 281, 0);
    }
    if (P->pill) {
        // 胶囊：驾驶模式读不到，显示档位（P/R/N/D、手动挡 1–9），没有档位显示「档位 --」
        uk_box(p, 128, 38, 19, P->pill_bg, 0, LV_ALIGN_CENTER, 0, 70);
        s_pill = label(p, &font_cnb_16, P->pill_txt, CX, 303, "档位 --");
    }
    create_fuel_gauge(p, P);
}

static void create(lv_obj_t *p)
{
    build(p);
}

static void update(const ride_state_t *s)
{
    // 续航 km，没有数据「--」
    char km[12];
    if (s->range_km >= 0) snprintf(km, sizeof km, "%d", s->range_km);
    else snprintf(km, sizeof km, "--");
    uk_numunit_set(s_range, km, "km");
    s_last = *s;
    int speed = uk_speed_ok(s) ? uk_speed(s) : 0;
    // At rest the shared readout shows the gear slot. Ride state has no gear.
    if (speed > 0)
        uk_text(s_speed, "%d", speed);
    else
        uk_text(s_speed, "--");

    if (s_pill) {
        if (s->gear) uk_text(s_pill, "档位 %c", s->gear);
        else uk_text(s_pill, "档位 --");
    }

    int fuel = s->fuel_pct;
    if (fuel < 0) fuel = 0;
    if (fuel > 100) fuel = 100;
    uk_arc_set(s_fuel, s->obd_connected && s->has_fuel ? fuel * 10 : 0);
}

static void tap(int x, int y)
{
    (void)x;
    (void)y;
    s_pal = (s_pal + 1) % PAL_N;
    lv_obj_clean(s_root);
    build(s_root);
    update(&s_last);
}

const dial_t dial_car_sweep = {"sweep", create, update, NULL, tap, DIAL_MAIN, &s_pal, PAL_N};
