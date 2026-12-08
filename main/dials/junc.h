#pragma once
// 摩托表盘右弧：离下个路口的进度（纯函数，不碰 LVGL）。主机上测：test/test_junc.c。
// 一段 = 从换到这个路口起，到走到路口为止。起始距离记成刚换到这个路口时的 nav_dist_m，超过 JUNC_CAP_M 按 JUNC_CAP_M 算
// （离路口很远时圆点停在起点那头，进到 1 km 内才开始走，走得动、看得出快慢）。
// 判定「换了一个路口」：刚开始导航、转向 nav_dir 变了、或距离比上一次突然变大超过 JUNC_JUMP_M
// （连续两个同向转弯、重新规划路线，距离会跳回去）。
#include <stdbool.h>

#define JUNC_CAP_M  1000   // 起始距离上限
#define JUNC_JUMP_M 30     // 距离回跳超过这么多米算新的一段（GPS 抖动一般几米）

typedef struct {
    bool on;       // 正在一段里
    char dir;      // 这一段的 nav_dir
    int start_m;   // 起始距离（已按上限截过）
    int last_m;    // 上一次的距离
} junc_t;

// nav：在导航中；dir、dist_m：ride_state 的 nav_dir、nav_dist_m。
// 返回 0..1000（0 = 起点那头，1000 = 到路口）；不在导航、距离无效时返回 -1，并清掉这一段
int junc_permille(junc_t *j, bool nav, char dir, int dist_m);
