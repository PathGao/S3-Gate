#pragma once
// 爬坡的仪表侧计算（docs/free-climb.md 第 6 节、docs/phone-app-design.md 第 5.5.2 节）。纯 C，主机上测：test/test_s3ext.c。
// 手机每秒发 #CS（已骑、剩余），两次之间仪表用轮速传感器的里程增量把读数往前推，剖面按剖面号和 #CS 对齐。
#include <math.h>
#include <stdbool.h>
#include "ride_state.h"
#include "s3ext.h"

#define CLIMB_AHEAD_M 200       // 前方坡度取当前位置往前这么远的平均
#define CLIMB_ADV_MAX_M 500     // 轮速推进的上限（手机断了 5 秒后读数本来就不显示，这里只防越推越远）

// 由最近一条 #CS 和 wheel_m 算 climb_done_m、climb_left_m（只在坡上推进），再更新 grade_ahead。
// #CS 到达和轮速里程变化时都调。
void climb_view_wheel(ride_state_t *s);
// 剖面里当前位置往前 CLIMB_AHEAD_M 的平均坡度 %。剖面号对不上、没有剖面、已骑不知道、
// 前方剖面不足 50 m（爬坡一期只有已爬的部分）时返回 NaN。
float climb_view_grade_ahead(const ride_state_t *s);

// 下面三个表盘也用，写成内联（预览程序不链接 climb_view.c）

// 剖面号对得上、可以画
static inline bool climb_view_profile_ok(const ride_state_t *s)
{
    return s->profile_n >= 2 && s->profile_step_m > 0 && s->profile_id == s->climb_pid;
}

// #CS 没过期（5 秒）且状态不是 0
static inline bool climb_view_live(const ride_state_t *s, int64_t now)
{
    return s->climb_state != 0 && s->climb_ms > 0 && now - s->climb_ms <= S3_STALE_MS;
}

// 当前实时坡度 %（#CG），没有或过期返回 NaN
static inline float climb_view_grade(const ride_state_t *s, int64_t now)
{
    if (s->grade_q == 0 || s->grade_ms <= 0 || now - s->grade_ms > S3_STALE_MS) return NAN;
    return s->grade_x10 / 10.0f;
}
