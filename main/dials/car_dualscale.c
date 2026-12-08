// 汽车 · 双刻度指针盘：0 点都在正上方，左边白色 0–100 逆时针（车速），右边橙色 0–50 顺时针
// （功率）：橙色指针，油车用发动机负荷近似（0–100% 映射到 0–50，不是真实功率），电车用电机功率 kW
// （0–50 kW，回收算 0），没有数据不画。红色长指针按车速往左扫。中间细圆环（不写品牌字样），
// 下方里程表格：总里程（OBD PID 0xA6，ride_state.odo_km），五格暗字是整公里的末五位，红格是 0.1 km；
// 车不支持或没连上时每格「-」。
#include <math.h>
#include "uk.h"
#include "app.h"

#define C_BG      0x050708
#define C_WHITE   0xC4B8CC
#define C_WBAR    0xB4AFBC
#define C_WDIM    0x24272B
#define C_ORANGE  0xE5C596
#define C_OMINOR  0xA8916E   // 细刻度在照片里比数字暗，按实测取
#define C_RING    0x1D2021
#define C_NEEDLE  0xFF5A55
#define C_ODO     0x24262A
#define C_ODO_TXT 0x34363C
#define C_RED     0xA8304F
#define C_PINK    0xE98AA8
#define C_KM      0x2C3036

enum {
    W_START = 136, W_SWEEP = 132,   // 白刻度：100 在 136°，0 在 268°
    O_START = 272, O_SWEEP = 132,   // 橙刻度：0 在 272°，50 在 404°
    NEEDLE_R0 = 86, NEEDLE_R1 = 190,
};

typedef struct {
    lv_obj_t *obj;
    lv_point_precise_t pts[2];
    int deg10;
} needle_t;
static needle_t s_needle, s_power;   // 红：车速；橙：负荷 / 电机功率
static lv_obj_t *s_odo[6];      // 0–4 整公里末五位，5 红格十分位
static int s_kind;              // ride_car_kind 上一次的结果

static lv_obj_t *text_at(lv_obj_t *p, const lv_font_t *font, uint32_t color, int x, int y, const char *text)
{
    lv_obj_t *label = uk_label(p, font, color, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(label, text);
    return label;
}

static void needle_set(needle_t *n, float deg)
{
    int d10 = (int)lroundf(deg * 10);
    if (d10 == n->deg10) return;
    n->deg10 = d10;
    float a = deg * 3.14159265f / 180.0f;
    n->pts[0] = (lv_point_precise_t){UK_C + NEEDLE_R0 * cosf(a), UK_C + NEEDLE_R0 * sinf(a)};
    n->pts[1] = (lv_point_precise_t){UK_C + NEEDLE_R1 * cosf(a), UK_C + NEEDLE_R1 * sinf(a)};
    lv_line_set_points(n->obj, n->pts, 2);
}

// 橙针和红针同样式（同粗细、圆头、同长度），颜色用橙刻度的色
static void needle_make(lv_obj_t *p, needle_t *n, uint32_t color)
{
    n->obj = lv_line_create(p);
    lv_obj_set_pos(n->obj, 0, 0);
    lv_obj_set_size(n->obj, UK_W, UK_W);
    lv_obj_set_style_line_width(n->obj, 8, 0);
    lv_obj_set_style_line_color(n->obj, lv_color_hex(color), 0);
    lv_obj_set_style_line_rounded(n->obj, true, 0);
    n->deg10 = -1;
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_CENTER, 0, 0);

    // 白刻度：每 2 一根暗短刻度，每 10 一根白粗刻度
    uk_ticks(p, 201, W_START, W_SWEEP, 50, 1000, 9, 9, 2, 2, C_WDIM, C_WDIM, -1, 0);
    // 20–100 是长白条；10 只有一小截靠里的短刻度；0 被指针盖住，不画
    uk_ticks(p, 189, W_START, W_SWEEP * 8 / 10, 8, 1, 19, 19, 5, 5, C_WBAR, C_WBAR, -1, 0);
    uk_ticks(p, 171, W_START + W_SWEEP * 9 / 10, 0, 1, 1, 7, 7, 5, 5, C_WBAR, C_WBAR, -1, 0);
    // 橙刻度：每 1 一根外圈短刻度，每 10 再往里加一根长刻度
    uk_ticks(p, 197, O_START, O_SWEEP, 50, 1000, 10, 10, 3, 3, C_OMINOR, C_OMINOR, -1, 0);
    uk_ticks(p, 183, O_START, O_SWEEP, 5, 1, 20, 20, 5, 5, C_ORANGE, C_ORANGE, -1, 0);

    static const struct { const char *t; int x, y; uint32_t c; } nums[] = {
        {"20", 168, 110, C_WHITE}, {"40", 113, 151, C_WHITE}, {"60", 87, 213, C_WHITE},
        {"80", 92, 279, C_WHITE}, {"100", 134, 334, C_WHITE},
        {"10", 302, 111, C_ORANGE}, {"20", 354, 153, C_ORANGE}, {"30", 378, 213, C_ORANGE},
        {"40", 372, 277, C_ORANGE}, {"50", 336, 331, C_ORANGE},
    };
    // 数字高 22–23 px：Noto Sans SC Bold 32 号等比缩到 92%
    for (unsigned i = 0; i < sizeof nums / sizeof nums[0]; i++) {
        lv_obj_t *l = text_at(p, &font_cnb_32, nums[i].c, nums[i].x, nums[i].y + 2, nums[i].t);
        lv_obj_set_style_transform_pivot_x(l, lv_pct(50), 0);
        lv_obj_set_style_transform_pivot_y(l, lv_pct(50), 0);
        lv_obj_set_style_transform_scale(l, 236, 0);
    }

    lv_obj_t *ring = uk_arc(p, 100, 3, 0, 360, C_RING, C_RING);
    (void)ring;

    // 里程表：五格暗字 + 一格红底（十分位）
    uk_box(p, 110, 25, 3, C_BG, C_ODO, LV_ALIGN_CENTER, 219 - UK_C, 384 - UK_C);
    for (int i = 0; i < 5; i++) s_odo[i] = text_at(p, &font_cn_20, C_ODO_TXT, 176 + i * 21, 384, "-");
    uk_box(p, 26, 26, 3, C_RED, 0, LV_ALIGN_CENTER, 287 - UK_C, 384 - UK_C);
    s_odo[5] = text_at(p, &font_cn_24, C_PINK, 287, 384, "-");
    text_at(p, &font_cn_14, C_KM, 232, 413, "km");

    needle_make(p, &s_power, C_ORANGE);   // 先建：两针重叠时红针在上
    uk_show(s_power.obj, false);
    needle_make(p, &s_needle, C_NEEDLE);
    needle_set(&s_needle, W_START + W_SWEEP);
    s_kind = CAR_KIND_NONE;
}

static void update(const ride_state_t *s)
{
    float v = uk_speed_ok(s) ? LV_CLAMP(0, uk_speed(s), 100) : 0;
    needle_set(&s_needle, W_START + W_SWEEP - v * W_SWEEP / 100.0f);
    // 橙针（0–50 刻度）：电车 = 电机功率 kW；油车 = 发动机负荷 % ÷ 2（近似，不是功率）；都没有不画
    s_kind = ride_car_kind(s, s_kind);
    float pw = -1;
    if (s_kind == CAR_KIND_EV && s->has_ev_kw) pw = s->ev_kw > 0 ? s->ev_kw : 0;   // 回收停在 0
    else if (s_kind != CAR_KIND_EV && s->obd_connected && s->has_load) pw = s->load_pct / 2.0f;
    uk_show(s_power.obj, pw >= 0);
    if (pw >= 0) needle_set(&s_power, O_START + LV_CLAMP(0, pw, 50) * O_SWEEP / 50.0f);
    // 总里程：超过 99999.9 km 像机械表一样只显示末五位
    uint32_t t = s->has_odo ? (uint32_t)(s->odo_km * 10 + 0.5f) : 0;
    for (int i = 0; i < 6; i++) {
        if (!s->has_odo) {
            uk_text(s_odo[i], "-");
            continue;
        }
        static const uint32_t DIV[6] = {100000, 10000, 1000, 100, 10, 1};
        uk_text(s_odo[i], "%u", (unsigned)(t / DIV[i] % 10));
    }
}

const dial_t dial_car_dualscale = {"dualscale", create, update, NULL, NULL, DIAL_MAIN};
