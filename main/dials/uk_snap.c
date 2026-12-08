// 对象截图（G15 跟手换表盘用，docs/operation-logic.md 10.13）。
// sdkconfig 没开 LV_USE_SNAPSHOT，这里照 LVGL 9.5 lv_snapshot_take_to_draw_buf 的做法自己画一遍：
// 建一个指向新缓冲的层，临时挂成显示器的当前层，把对象和它的子对象画进去，等所有绘制任务做完再挂回去。
// 只截整块对象（不处理被上面兄弟对象盖住的部分），表盘容器正好是这种情况。
#include "uk.h"
#include "core/lv_refr_private.h"
#include "display/lv_display_private.h"
#include "draw/lv_draw_private.h"

lv_draw_buf_t *uk_snap(lv_obj_t *o)
{
    lv_obj_update_layout(o);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    // 466×466 RGB565 约 424 KB：lv_malloc 走 clib malloc，16 KB 以上的申请落在 PSRAM，不占内部 RAM
    lv_draw_buf_t *b = lv_draw_buf_create(lv_area_get_width(&a), lv_area_get_height(&a), LV_COLOR_FORMAT_RGB565,
                                          LV_STRIDE_AUTO);
    if (!b) return NULL;
    lv_draw_buf_clear(b, NULL);   // 表盘没画到的地方是屏幕的黑底

    lv_layer_t layer;
    lv_layer_init(&layer);
    layer.draw_buf = b;
    layer.buf_area = a;
    layer.color_format = LV_COLOR_FORMAT_RGB565;
    layer._clip_area = a;
    layer.phy_clip_area = a;
    lv_draw_unit_send_event(NULL, LV_EVENT_CHILD_CREATED, &layer);

    lv_display_t *old = lv_refr_get_disp_refreshing(), *d = lv_obj_get_display(o);
    lv_layer_t *head = d->layer_head;
    d->layer_head = &layer;
    lv_refr_set_disp_refreshing(d);
    lv_obj_redraw(&layer, o);
    layer.all_tasks_added = true;
    while (layer.draw_task_head) {
        lv_draw_dispatch_wait_for_request();
        lv_draw_dispatch();
    }
    d->layer_head = head;
    lv_refr_set_disp_refreshing(old);
    lv_draw_unit_send_event(NULL, LV_EVENT_SCREEN_LOAD_START, &layer);
    lv_draw_unit_send_event(NULL, LV_EVENT_CHILD_DELETED, &layer);
    return b;
}
