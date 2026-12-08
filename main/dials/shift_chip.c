#include "shift_chip.h"
#include "bike.h"

#define CHIP_H 28
#define ARW_W 12   // 方向箭头三角：宽 12、高 11（字体里没有 ↑↓，画三角）
#define ARW_H 11

// 方向箭头：user_data 1 = 朝上（换重），2 = 朝下（换轻）。和「换重/换轻」同色
static void arrow_draw(lv_event_t *e)
{
    lv_obj_t *o = lv_event_get_target(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    bool up = (uintptr_t)lv_obj_get_user_data(o) == 1;
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color = lv_color_hex(BK_D_ACCENT);
    float x0 = a.x1, x1 = a.x2 + 1, y0 = a.y1, y1 = a.y2 + 1;
    d.p[0] = (lv_point_precise_t){(x0 + x1) / 2, up ? y0 : y1};
    d.p[1] = (lv_point_precise_t){x0, up ? y1 : y0};
    d.p[2] = (lv_point_precise_t){x1, up ? y1 : y0};
    lv_draw_triangle(lv_event_get_layer(e), &d);
}

lv_obj_t *shift_chip_create(lv_obj_t *p, int y)
{
    lv_obj_t *c = uk_box(p, LV_SIZE_CONTENT, CHIP_H, CHIP_H / 2, BK_D_FG, 0, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_set_style_pad_hor(c, 8, 0);
    lv_obj_set_style_min_width(c, 166, 0);   // 盖住下面状态条的时间和电量（约 159..289），再宽两端就被圆切
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(c, 5, 0);
    lv_obj_t *arw = lv_obj_create(c);                                // 0 方向箭头（设计稿「↑ 换重」「↓ 换轻」）
    lv_obj_remove_style_all(arw);
    lv_obj_remove_flag(arw, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(arw, ARW_W, ARW_H);
    lv_obj_add_event_cb(arw, arrow_draw, LV_EVENT_DRAW_MAIN, NULL);
    uk_label(c, &font_cnb_20, BK_D_ACCENT, LV_ALIGN_DEFAULT, 0, 0); // 1「换重」/「换轻」
    uk_label(c, &font_mb_20, 0xFFFFFF, LV_ALIGN_DEFAULT, 0, 0);    // 2 档位 50x15
    uk_box(c, 4, 4, 2, 0xB8BEC4, 0, LV_ALIGN_DEFAULT, 0, 0);       // 3 档位和踏频之间的点
    uk_label(c, &font_cn_20, 0xB8BEC4, LV_ALIGN_DEFAULT, 0, 0);    // 4「踏频」（没有齿比时）
    uk_label(c, &font_mb_20, 0xFFFFFF, LV_ALIGN_DEFAULT, 0, 0);    // 5 踏频数字（不带 rpm：圆屏顶上放不下）
    lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
    return c;
}

void shift_chip_update(lv_obj_t *c, const ride_state_t *s)
{
    bool on = s->model_on && (s->shift_dir == 1 || s->shift_dir == 2);
    uk_show(c, on);
    if (!on) return;
    lv_obj_t *arw = lv_obj_get_child(c, 0), *dir = lv_obj_get_child(c, 1), *gear = lv_obj_get_child(c, 2),
             *dot = lv_obj_get_child(c, 3), *name = lv_obj_get_child(c, 4), *cad = lv_obj_get_child(c, 5);
    uintptr_t up = s->shift_dir == 1 ? 1 : 2;
    if ((uintptr_t)lv_obj_get_user_data(arw) != up) {
        lv_obj_set_user_data(arw, (void *)up);
        lv_obj_invalidate(arw);
    }
    uk_text(dir, s->shift_dir == 1 ? "换重" : "换轻");
    bool g = s->shift_f && s->shift_r;
    uk_show(gear, g);
    if (g) uk_text(gear, "%dx%d", s->shift_f, s->shift_r);
    // 有齿比：换后踏频；没有：只提示当前踏频偏离习惯
    uk_show(name, !g);
    if (!g) uk_text(name, "踏频");
    int v = g ? s->tgt_cad : (int)(s->cadence_rpm + 0.5f);
    uk_show(dot, g && v > 0);
    uk_show(cad, v > 0);
    uk_text(cad, "%d", v);
}
