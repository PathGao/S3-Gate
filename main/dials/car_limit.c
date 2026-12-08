// 汽车 · 超大车速：右上限速牌、车速下面蓝色椭圆光斑、右侧盲区提示弧、底部续航和绿弧（油量/电量 fuel_pct，没读到是空槽）
#include <math.h>
#include "uk.h"
#include "app.h"

#define C_BG      0x06060F
#define C_SPEED   0xEABEDE
#define C_SPOT    0x082EC4
#define C_SPOT_HALO 0x061C70
#define C_PILL    0xB4A4B6
#define C_SIGN_RING 0xD8305E
#define C_SIGN_HALO 0x50142C
#define C_SIGN_IN 0xFCC0E0
#define C_SIGN_TXT 0x200010
#define C_SIDE_OFF 0x2A0E16   // 盲区提示弧：没有数据，只留暗槽
#define C_GREEN   0x62BA74
#define C_GREEN_OFF 0x16301D   // 油量弧的空槽：没读到油量时只剩这一段暗槽
#define C_RANGE   0x9890A0

// 车速字体：S3GateSansMd 198（「20」字高 144，0 笔画 22）
#define F_SPEED   font_smd_198

enum {
    SPOT_CX = 231, SPOT_CY = 304, SPOT_RX = 157, SPOT_RY = 35,
    SIGN_X = 337, SIGN_Y = 106, SIGN_R = 30, SIGN_IN_R = 25,
    SPEED_CX = 229, SPEED_CY = 230,
};

static lv_obj_t *s_speed, *s_limit, *s_range, *s_fuel;

static void ellipse(lv_layer_t *layer, int cx, int cy, int rx, int ry, uint32_t c, lv_opa_t opa)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(c);
    d.bg_opa = opa;
    for (int y = -ry; y <= ry; y++) {
        float t = (float)y / ry;
        int hw = (int)lroundf(rx * sqrtf(LV_MAX(0.0f, 1.0f - t * t)));
        if (hw <= 0) continue;
        lv_area_t a = {cx - hw, cy + y, cx + hw - 1, cy + y};
        lv_draw_rect(layer, &d, &a);
    }
}

static void spot_draw(lv_event_t *e)
{
    lv_area_t b;
    lv_obj_get_coords(lv_event_get_target(e), &b);
    lv_layer_t *layer = lv_event_get_layer(e);
    // 光斑边缘发虚：外面两圈半透明
    ellipse(layer, b.x1 + SPOT_CX, b.y1 + SPOT_CY, SPOT_RX + 3, SPOT_RY + 3, C_SPOT_HALO, LV_OPA_60);
    ellipse(layer, b.x1 + SPOT_CX, b.y1 + SPOT_CY, SPOT_RX + 1, SPOT_RY + 1, C_SPOT, LV_OPA_70);
    ellipse(layer, b.x1 + SPOT_CX, b.y1 + SPOT_CY, SPOT_RX - 1, SPOT_RY - 1, C_SPOT, LV_OPA_COVER);
}

static lv_obj_t *at(lv_obj_t *p, const lv_font_t *f, uint32_t c, int x, int y, const char *t)
{
    lv_obj_t *l = uk_label(p, f, c, LV_ALIGN_CENTER, x - UK_C, y - UK_C);
    lv_label_set_text(l, t);
    return l;
}

static void create(lv_obj_t *p)
{
    uk_box(p, UK_W, UK_W, 0, C_BG, 0, LV_ALIGN_CENTER, 0, 0);

    // 顶部小胶囊（一段灰色短条）
    uk_box(p, 38, 10, 5, C_PILL, 0, LV_ALIGN_CENTER, 239 - UK_C, 21 - UK_C);

    // 右侧盲区提示弧：-21°..21°，外沿半径 213，宽 9；没有盲区数据，只画暗槽
    uk_arc(p, 213, 9, -21, 42, C_SIDE_OFF, C_SIDE_OFF);
    // 底部绿弧：92°..116°，外沿半径 218，宽 8。按油量从左端往右填（同 car_bluearc）
    s_fuel = uk_arc(p, 218, 8, 92, 24, C_GREEN_OFF, C_GREEN);
    lv_arc_set_mode(s_fuel, LV_ARC_MODE_REVERSE);

    lv_obj_t *spot = lv_obj_create(p);
    lv_obj_remove_style_all(spot);
    lv_obj_remove_flag(spot, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(spot, UK_W, UK_W);
    lv_obj_center(spot);
    lv_obj_add_event_cb(spot, spot_draw, LV_EVENT_DRAW_MAIN, NULL);

    s_speed = at(p, &F_SPEED, C_SPEED, SPEED_CX, SPEED_CY, "--");
    // 两位数之间要空 24 px，这款字默认 20：正字距 +4
    lv_obj_set_style_text_letter_space(s_speed, 4, 0);

    // 限速牌：红圈粉底黑字，外面一圈暗红辉光
    uk_dot(p, SIGN_R + 3, C_SIGN_HALO, LV_ALIGN_CENTER, SIGN_X - UK_C, SIGN_Y - UK_C);
    uk_dot(p, SIGN_R, C_SIGN_RING, LV_ALIGN_CENTER, SIGN_X - UK_C, SIGN_Y - UK_C);
    uk_dot(p, SIGN_IN_R, C_SIGN_IN, LV_ALIGN_CENTER, SIGN_X - UK_C, SIGN_Y - UK_C);
    s_limit = at(p, &font_cnb_32, C_SIGN_TXT, SIGN_X, SIGN_Y, "--");

    s_range = at(p, &font_cn_24, C_RANGE, 234, 412, "--km");
    lv_obj_set_style_text_letter_space(s_range, 2, 0);
}

static void update(const ride_state_t *s)
{
    // 续航 km，没有数据「--km」
    if (s->range_km >= 0) uk_text(s_range, "%dkm", s->range_km);
    else uk_text(s_range, "--km");
    uk_text(s_speed, uk_speed_ok(s) ? "%d" : "--", uk_speed(s));
    uk_arc_set(s_fuel, s->obd_connected && s->has_fuel ? LV_CLAMP(0, s->fuel_pct, 100) * 10 : 0);
    // 限速牌：导航中前方有测速电子眼时手机发 #k（cam_limit），没有就「--」。
    // 三位数（100、120）用小一号才放得进内圈（直径 50）
    const lv_font_t *f = s->cam_limit >= 100 ? &font_cnb_24 : &font_cnb_32;
    if (lv_obj_get_style_text_font(s_limit, 0) != f) lv_obj_set_style_text_font(s_limit, f, 0);
    uk_text(s_limit, s->cam_limit > 0 ? "%d" : "--", s->cam_limit);
}

const dial_t dial_car_limit = {"limit", create, update, NULL, NULL, DIAL_MAIN};
