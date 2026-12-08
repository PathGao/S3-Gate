# 板载 IMU 装车实测清单

板上 QMI8658 的读数怎么用：`main/main.c` 的 `level_task`（50 Hz 读，0.1 秒写一次 ride_state），G 值算法在 `main/gforce.c`，主机测试 `test/test_gforce.c`。下面这些只能装车测，主机测试测不出来。

## G1 G 值的方向和零点（car_gtarget、car_gcross、car_gbullseye、car_gforce、car_camo、摩托地图右弧）

- 怎么测：仪表按最终位置装好，开机后车停稳 2 秒以上（2 秒内没数，表盘显示「--」、红点在中心）。
- 停着时：四个 G 值表盘读数应在 0.02 g 以内，红点在中心。不在中心说明重力基准没取好，记下读数。
- 平路起步用力踩油门：红点往上，car_gforce 上半、car_gbullseye 合成读数变大。往下说明前后反了。
- 向右转弯：红点往右，car_gforce 右读数有数。往左说明左右反了。
- 方向不对改 `main/gforce.c` 顶部 `G_YAW_DEG`：前后左右都反 → 180；横纵对调（平放且屏幕上方没朝车头）→ 90 或 -90，看哪个对。改完重新烧录再测一遍。
- 芯片轴到屏幕轴的换算在 `main/main.c` 的 `chip_to_screen`（2026-12-06 实机标定过），一般不用动。
- 顺带看：怠速和过坑时红点抖不抖。抖得厉害就把 `gforce.c` 的 `TAU_S`（现在 0.2 秒）调大。
