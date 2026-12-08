#pragma once
// 导航特效（G13，docs/operation-logic.md 10.13）：盖在当前表盘上面放一小段动画，放完自己删掉。
//   经停点（#J，导航中）：3 秒。中间一圈圈往外扩的绿环，打勾的圆章弹出来，下面「到达经停点」
//   到达终点（方向变成 A）：7 秒。彩纸从上往下飘、中间方格旗和「已到达目的地」；手机发过 #O 就在下面加一行里程和用时
// 图形全是自己画的（矩形、圆、线），不用任何品牌素材。像素风导航（M01）有自己的到达页，不放。
// 特效挂在表盘容器上：换表盘、进菜单时跟着表盘一起删掉，不会留在别的页面上。
#include <stdbool.h>
#include "lvgl.h"
#include "ride_state.h"

// app.c 每次 tick 在表盘层调。box = 当前表盘容器，own_arrive = 这个表盘自己画到达页（不放特效）
void fx_tick(const ride_state_t *s, lv_obj_t *box, bool own_arrive);
// 直接放一段（预览工具出图用）：kind FX_WAYPOINT / FX_ARRIVE
enum { FX_NONE, FX_WAYPOINT, FX_ARRIVE };
void fx_start(lv_obj_t *box, int kind, const ride_state_t *s);
// 特效正在放：地图表盘这期间不画地图叠加和抬头元素（限速牌、红环、胶囊），特效的字后面不透出别的字
bool fx_active(void);
