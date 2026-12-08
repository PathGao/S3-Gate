// 汽车 · 电量格大字：外圈青色光环，顶部十格斜条电量和百分比（我们用油量/电量 fuel_pct），
// 下面一条细横线带白色竖向圆角小条，中间方正大字车速和 KM/H，底部四轮胎压（没有数据，显示「--」）。
#include <math.h>
#include "uk.h"
#include "app.h"

#define C_BG      0x1E1E3A
#define C_GLOW_O  0x0A3F88
#define C_GLOW_M  0x2E95D8
#define C_RING    0x68FAFF
#define C_HALO    0x131650
#define C_HALO2   0x0A2A72
#define C_TEXT    0xDED3EC
#define C_UNIT    0xBAAECC
#define C_CELL    0xCFC5E1
#define C_CELL_OFF 0x3E3A58
#define C_LINE    0x4A4664
#define C_LABEL   0xAD9EC0
#define C_BAR     0x978EB0

enum { CELLS = 10 };
// 车速逐位摆：数字等宽（「1」和「9」占一样宽的格），每位一个 label，固定步进。
// 步进和中心按同值图「19」量：「1」中心 162、「9」中心 308。三位数整体等比缩到 90% 才放得进光环。
enum { SP_DIGITS = 3, SP_STEP = 146, SP_CX = 236, SP_CY = 228 };

static lv_obj_t *s_dig[SP_DIGITS], *s_pct, *s_cell_on[CELLS];
static lv_point_precise_t s_cell_pts[CELLS][2], s_on_pts[CELLS][2];
static int s_fuel = -2;   // -1：没有油量数据；-2：还没刷新过

// 第 i 格（共 n 格）亮多少：0 全暗，1 满格，中间是正在减少的那一格。pct < 0 表示没有数据。
static float cell_fill(int pct, int i, int n)
{
    if (pct < 0) return 0;
    float f = pct * n / 100.0f - i;
    return f < 0 ? 0 : f > 1 ? 1 : f;
}

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *font, uint32_t color, int x, int y, const char *text)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(label, text);
    return label;
}

static void scale_text(lv_obj_t *label, int scale)
{
    lv_obj_set_style_transform_pivot_x(label, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(label, lv_pct(50), 0);
    lv_obj_set_style_transform_scale(label, LV_CLAMP(231, scale, 281), 0);
}

static lv_obj_t *line_at(lv_obj_t *p, lv_point_precise_t *pts, int w, uint32_t c, bool round)
{
    lv_obj_t *l = lv_line_create(p);
    lv_obj_set_pos(l, 0, 0);
    lv_obj_set_size(l, UK_W, UK_W);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_color(l, lv_color_hex(c), 0);
    lv_obj_set_style_line_rounded(l, round, 0);
    lv_line_set_points(l, pts, 2);
    return l;
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_CENTER, 0, 0);
    // 光环：外层暗蓝、中层蓝、里面亮青，叠出发光的样子
    uk_arc(p, 233, 18, 0, 360, C_GLOW_O, C_GLOW_O);
    uk_arc(p, 230, 14, 0, 360, C_GLOW_M, C_GLOW_M);
    uk_arc(p, 227, 9, 0, 360, C_RING, C_RING);
    // 光环往里的蓝色余晖
    uk_arc(p, 216, 14, 0, 360, C_HALO, C_HALO);
    uk_arc(p, 216, 6, 0, 360, C_HALO2, C_HALO2);

    // 十格斜条：每格是一根向右上斜的粗线，暗底上再叠一根亮线。
    // 每格本身也是进度条：满格整根亮，正在减少的那格从底往上按剩余比例亮。
    for (int i = 0; i < CELLS; i++) {
        float x = 141 + i * 8.1f;
        s_cell_pts[i][0] = (lv_point_precise_t){x, 101};
        s_cell_pts[i][1] = (lv_point_precise_t){x + 12, 63};
        line_at(p, s_cell_pts[i], 4, C_CELL_OFF, false);
        s_on_pts[i][0] = s_on_pts[i][1] = s_cell_pts[i][0];
        s_cell_on[i] = line_at(p, s_on_pts[i], 4, C_CELL, false);
        lv_obj_add_flag(s_cell_on[i], LV_OBJ_FLAG_HIDDEN);
    }
    s_pct = text_at(p, &font_rcbi_40, C_TEXT, 297, 85, "--%");
    lv_obj_set_style_text_letter_space(s_pct, 4, 0); // 「86%」比 rcbi_40 默认宽约 13 px，加正字距撑开（不压字）

    static lv_point_precise_t rule[] = {{58, 122}, {408, 122}};
    line_at(p, rule, 4, C_LINE, true);
    // 横线上的白色竖向圆角小条。
    // 横线实际占第 120–123 行（中线 121.5）：小条宽 4 高 12，占 x 241–244、y 116–127，
    // 上下各伸出横线 4 px，竖直中心 121.5 和横线中线重合，横向中心 242.5 同原来圆点
    uk_box(p, 4, 12, 2, C_TEXT, 0, LV_ALIGN_TOP_LEFT, 241, 116);

    // 车速：S3GateWide-900（Orbitron Black），每位一格
    for (int i = 0; i < SP_DIGITS; i++) {
        s_dig[i] = text_at(p, &font_sw9_185, C_TEXT, SP_CX, SP_CY, "");
        lv_obj_set_width(s_dig[i], SP_STEP);
    }
    text_at(p, &font_mbi_32, C_UNIT, 236, 326, "KM/H");

    // 胎压：左前、右前、左后、右后，没有数据
    text_at(p, &font_rcbi_40, C_TEXT, 170, 385, "--");
    text_at(p, &font_rcbi_40, C_TEXT, 302, 386, "--");
    text_at(p, &font_rcbi_40, C_TEXT, 168, 424, "--");
    text_at(p, &font_rcbi_40, C_TEXT, 305, 425, "--");
    scale_text(text_at(p, &font_cnb_24, C_LABEL, 233, 393, "胎压"), 281);
    text_at(p, &font_cnb_14, C_BAR, 233, 422, "bar");
}

static void update(const ride_state_t *s)
{
    char buf[12];
    int n;
    if (uk_speed_ok(s))
        n = snprintf(buf, sizeof buf, "%d", LV_CLAMP(0, uk_speed(s), 999));
    else
        n = snprintf(buf, sizeof buf, "--");
    int step = n >= 3 ? SP_STEP * 9 / 10 : SP_STEP;
    for (int i = 0; i < SP_DIGITS; i++) {
        if (i >= n) {
            lv_obj_add_flag(s_dig[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        char ch[2] = {buf[i], 0};
        lv_label_set_text(s_dig[i], ch);
        lv_obj_align(s_dig[i], LV_ALIGN_CENTER, SP_CX - UK_C + (2 * i - (n - 1)) * step / 2, SP_CY - UK_C);
        scale_text(s_dig[i], n >= 3 ? 231 : 256);
        lv_obj_remove_flag(s_dig[i], LV_OBJ_FLAG_HIDDEN);
    }
    int fuel = s->obd_connected && s->has_fuel ? LV_CLAMP(0, s->fuel_pct, 100) : -1;
    if (fuel >= 0) uk_text(s_pct, "%d%%", fuel);
    else uk_text(s_pct, "--%%");
    if (fuel == s_fuel) return;
    s_fuel = fuel;
    for (int i = 0; i < CELLS; i++) {
        float f = cell_fill(fuel, i, CELLS);
        lv_point_precise_t a = s_cell_pts[i][0], b = s_cell_pts[i][1];
        s_on_pts[i][1] = (lv_point_precise_t){a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f};
        lv_line_set_points(s_cell_on[i], s_on_pts[i], 2);
        if (f > 0) lv_obj_remove_flag(s_cell_on[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_cell_on[i], LV_OBJ_FLAG_HIDDEN);
    }
}

const dial_t dial_car_bars = {"bars", create, update, NULL, NULL, DIAL_MAIN};
