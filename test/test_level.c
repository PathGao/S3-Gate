// 主机上跑：cc -I main test/test_level.c main/level.c -lm -o /tmp/t && /tmp/t
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "level.h"

#define DT 0.02f

// 设备顺时针转 deg 度、竖着放时，屏幕坐标里的重力。
static void tilt(float deg, float *gx, float *gy)
{
    float r = deg * (float)M_PI / 180.0f;
    *gx = sinf(r);
    *gy = cosf(r);
}

static int feed(level_t *s, float device_deg, float seconds)
{
    float gx, gy;
    tilt(device_deg, &gx, &gy);
    int out;
    for (int i = 0; i < (int)(seconds / DT); i++) level_step(s, gx, gy, 0, DT, &out);
    return s->shown_deg;
}

static int near(int a, int b, int tol)
{
    int d = abs(a - b) % 360;
    if (d > 180) d = 360 - d;
    return d <= tol;
}

int main(void)
{
    level_t s;
    int out;

    // 停稳后转到位；画面方向和设备相反
    level_reset(&s);
    assert(near(feed(&s, -45, 2), 45, 2));
    assert(near(feed(&s, 30, 2), -30, 2));

    // 吸附：离 90° 整数倍 8° 以内吸过去，超出不吸
    level_reset(&s);
    assert(feed(&s, 5, 2) == 0);
    assert(feed(&s, 85, 2) == -90);
    assert(near(feed(&s, 70, 2), -70, 2));

    // 没停稳不更新：0.3 秒内还没变
    level_reset(&s);
    feed(&s, 0, 2);
    assert(feed(&s, 60, 0.3f) == 0);

    // 骑车晃动：±15° 1Hz 来回摆，一直锁在原来的角度
    level_reset(&s);
    feed(&s, 0, 2);
    for (int i = 0; i < 500; i++) {
        float gx, gy;
        tilt(15.0f * sinf(2.0f * (float)M_PI * i * DT), &gx, &gy);
        level_step(&s, gx, gy, 0, DT, &out);
        assert(s.shown_deg == 0);
    }

    // 缓动：大角度变化不是一步跳过去，中间有过渡值
    level_reset(&s);
    feed(&s, 0, 2);
    float gx, gy;
    tilt(90, &gx, &gy);
    int steps_changed = 0;
    for (int i = 0; i < 100; i++)
        if (level_step(&s, gx, gy, 0, DT, &out)) steps_changed++;
    assert(s.shown_deg == -90 && steps_changed >= 5);

    // 跨 ±180°：走近路，不经过 0°
    level_reset(&s);
    feed(&s, 150, 2);
    tilt(-150, &gx, &gy);
    for (int i = 0; i < 150; i++)
        if (level_step(&s, gx, gy, 0, DT, &out)) assert(abs(out) >= 150);
    assert(near(s.shown_deg, 150, 2));

    // 平放：方向不可信，不改角度
    level_reset(&s);
    feed(&s, 30, 2);
    int before = s.shown_deg;
    for (int i = 0; i < 150; i++) assert(!level_step(&s, 0.05f, 0.05f, 1.0f, DT, &out));
    assert(s.shown_deg == before);

    // 晃动（合力 1.5g）：丢弃
    for (int i = 0; i < 150; i++) assert(!level_step(&s, 1.5f, 0, 0, DT, &out));

    // 开机第一次直接到位
    level_reset(&s);
    tilt(-90, &gx, &gy);
    int first = 0, n = 0;
    for (int i = 0; i < 100; i++)
        if (level_step(&s, gx, gy, 0, DT, &out)) { first = out; n++; }
    assert(n == 1 && first == 90);

    puts("level: all passed");
    return 0;
}
