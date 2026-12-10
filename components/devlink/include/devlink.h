#pragma once
// devlink：现场调试回传（协议 docs/devlink.md）。日志、指标、事件、语音、崩溃转储经手机 BLE 上传，
// 下行命令走 #DL,<json>，新固件经 WiFi 下载、在「安静时刻」自动切换。
// menuconfig 关掉 CONFIG_DEVLINK 时下面全是空函数，组件不编进固件。
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "sdkconfig.h"

#if CONFIG_DEVLINK
// main.c 在 ble_start() 之后调一次：装日志钩子、建任务、在 lv_layer_top 上放提示标签（自己拿 disp_lock）
void devlink_start(void);
// ble.c 收到 "#DL," 开头的写入时调（n 不含前缀）。只拷进队列，在 devlink 任务里解析执行
void devlink_on_cmd(const char *json, size_t n);
// 这次开机是 devlink 发起的重启（OTA 切换、reboot 命令、自检回滚）：app.c 不停在开机主页，直接回上次的表盘
bool devlink_quick_boot(void);
// 麦克风钩子（music_mic.c 的任务里调）：要录音时返回 true，任务就开麦
bool devlink_mic_wanted(void);
// 交一帧 16 kHz 单声道 PCM。录音中返回 true（这帧归录音，频谱让路），否则 false
bool devlink_mic_feed(const int16_t *pcm, size_t n);
#else
static inline void devlink_start(void) {}
static inline void devlink_on_cmd(const char *json, size_t n) { (void)json; (void)n; }
static inline bool devlink_quick_boot(void) { return false; }
static inline bool devlink_mic_wanted(void) { return false; }
static inline bool devlink_mic_feed(const int16_t *pcm, size_t n) { (void)pcm; (void)n; return false; }
#endif
