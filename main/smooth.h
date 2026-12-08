#pragma once
#include <stdbool.h>
#include <stdint.h>

// 驾驶平顺度（汽车三圆环表盘顶上那行「柔和绿灯 / 绿73%·20分」）。纯计算，主机上测：test/test_smooth.c。
// 蓝牙任务每秒在 ride_state_update 的锁里喂一拍（ble.c 的 tick_fn），开机算新行程，不存 NVS。
// 每一拍：车速 > SMOOTH_MOVING_KMH 且有 G 值时判一次，合成水平 G（√(横向² + 纵向²)）< SMOOTH_CALM_G 算「柔和」。
// 平顺占比 = 柔和秒 ÷ 判过的秒。分钟数从第一次判到行驶那一拍起算墙上时间，停车等灯也接着走。

// 0.15 g ≈ 1.5 m/s²：平常起步、刹车、过弯一般在 0.1–0.2 g，明显的急加速、急刹车、急转弯在 0.3 g 以上
#define SMOOTH_CALM_G 0.15f
// 高于这个车速才算行驶：停车怠速时车身晃动、开关门不算进占比
#define SMOOTH_MOVING_KMH 3.0f

typedef struct {
    bool started;        // 判到过一次行驶
    uint32_t trip_s;     // 从第一次行驶起的秒数
    uint32_t judged_s;   // 行驶中且有 G 值、判过的秒数
    uint32_t calm_s;     // 其中柔和的秒数
} smooth_t;

void smooth_reset(smooth_t *s);

// 每秒一拍。speed_ok：现在有有效车速（speed_src != SPD_NONE）。
// 写出平顺占比（0..100，四舍五入）和分钟数（向下取整）；has_g 为 false 或还没判过行驶时两项都写 -1
void smooth_tick(smooth_t *s, bool speed_ok, float kmh, bool has_g, float g_lat, float g_lon, int *pct, int *min);
