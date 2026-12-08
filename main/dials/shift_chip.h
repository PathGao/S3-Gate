#pragma once
// 换挡提示条（docs/phone-app-design.md 第 5.5.4 节）：骑行模型给出换挡建议时，盖在自行车表盘顶部状态条的位置，
// 「换重 50x15 · 92」= 换重到 50x15、换后踏频 92；「换轻」同理。没下发齿比时是「换重 踏频 102」（当前踏频）。
// 不带 rpm 单位：圆屏顶上 28 px 高的条最宽约 190 px，带上就被圆切。
// 建议的显示时长由模型管（MODEL_SHOW_S 至少 3 秒），这里只照 ride_state 画；没有建议时整条隐藏，露出状态条。
// 叠在 bike_grid、bike_cards、bike_graph、bike_climb、bike_turn 上；在表盘 create 的最后建（在其他对象上面）。
#include "uk.h"

lv_obj_t *shift_chip_create(lv_obj_t *p, int y);
void shift_chip_update(lv_obj_t *chip, const ride_state_t *s);
