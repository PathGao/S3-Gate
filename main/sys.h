#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

// 系统功能：电源芯片 AXP2101（电量、充电、电源键、关机）、时钟芯片 PCF85063、
// 亮度、音量、自动熄屏时长（存 NVS 的 "sys" 命名空间）、提示音。
// 电量和充电状态每 2 秒写进 ride_state（sys_* 字段）。

// lwIP（devlink 的 OTA 用 WiFi 时链进来）有个同名的 sys_init，链接冲突。改名只在这一行，sys.c、main.c 照旧写 sys_init
#define sys_init s3_sys_init
void sys_init(void);   // disp_init 之后调用（I2C 总线由显示驱动先建好）

// 电源键：短按、长按（约 1.5 秒）。取走一个事件，没有返回 SYS_KEY_NONE。
// 按住 10 秒电源芯片会直接断电，那是死机时的兜底。
enum { SYS_KEY_NONE, SYS_KEY_SHORT, SYS_KEY_LONG };
int sys_key_take(void);

void sys_poweroff(void);   // 存好设置后断电，不返回

int sys_brightness(void);            // 5..100
void sys_set_brightness(int pct);    // 立即生效并保存
int sys_volume(void);                // 0..100
void sys_set_volume(int pct);        // 保存，并按新音量响一声
void sys_beep(void);                 // 短促提示音（音量为 0 时不响）
int sys_sleep_s(void);               // 自动熄屏时长，秒；0 = 从不
void sys_set_sleep_s(int s);

// 本地时间。从没对过时返回 false。
bool sys_clock(struct tm *out);
// 手机对时：UTC 秒数和时区（分钟，东八区 480）。写进系统时间和时钟芯片。
void sys_set_clock(int64_t unix_s, int tz_min);
