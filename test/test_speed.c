// 主机上跑：cc -I main test/test_speed.c main/speed.c -o /tmp/t && /tmp/t
#include <assert.h>
#include <stdio.h>
#include "speed.h"

int main(void)
{
    speed_in_t in[4] = {0};

    // 什么都没有
    assert(speed_pick(in, 0) == SPD_NONE);

    // 只有手机
    in[SPD_PHONE] = (speed_in_t){true, 30, 1000};
    assert(speed_pick(in, 1000) == SPD_PHONE);
    assert(speed_pick(in, 1000 + SPEED_PHONE_TIMEOUT_MS - 1) == SPD_PHONE);
    assert(speed_pick(in, 1000 + SPEED_PHONE_TIMEOUT_MS) == SPD_NONE);

    // 传感器优先于手机
    in[SPD_CSC] = (speed_in_t){true, 25, 2000};
    assert(speed_pick(in, 2000) == SPD_CSC);
    // 传感器过期、手机没过期 → 退回手机
    in[SPD_PHONE].ms = 5500;
    assert(speed_pick(in, 2000 + SPEED_CSC_TIMEOUT_MS) == SPD_PHONE);
    // 传感器断开（valid=false）即使时间没过期也不用
    in[SPD_CSC].valid = false;
    assert(speed_pick(in, 2001) == SPD_PHONE);

    // OBD 在传感器之后、手机之前
    in[SPD_CSC] = (speed_in_t){true, 25, 2000};
    in[SPD_OBD] = (speed_in_t){true, 60, 2000};
    assert(speed_pick(in, 2000) == SPD_CSC);
    in[SPD_CSC].valid = false;
    assert(speed_pick(in, 2000) == SPD_OBD);

    puts("test_speed ok");
    return 0;
}
