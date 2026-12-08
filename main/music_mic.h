#pragma once
// 仪表自带麦克风（ES7210，I2S）做音乐频谱的兜底来源，见 music_spec.h。
// 只在这三条都满足时开麦：条条表盘开着（music_spec_wanted）、屏幕亮着、手机 0.5 秒没来频谱。任一条不满足就关掉 I2S 接收。
// 每 50 ms 读 800 个 16 kHz 单声道样本，取最后 512 个做 FFT，压成 16 段写进 ride_state。
// 频谱用的声音只在这个任务的静态缓冲里过一遍：不存 flash、不留副本，下一帧直接覆盖。
// 例外：按住 BOOT 键录音（devlink，docs/devlink.md 第 5 节）时，这个任务照常开麦，把每帧 PCM 交给 devlink_mic_feed，
// 降到 8 kHz μ-law 存在 PSRAM（最长 30 秒），松开后经蓝牙发给手机，传完释放。录音期间频谱让路。
void music_mic_start(void);
