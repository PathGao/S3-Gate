#pragma once
// 底图和表盘共用的几何常量。tools/gen_bg/gen_bg.c 画底图、main/dials/*.c 叠数字都用这里的数，
// 改一处两边一起变。坐标是屏幕像素，圆心 (233, 233)。

// ---- 自行车 · grid（白天数据格） ----
#define GRID_R      206   // 数据格能用的半径，外面是速度环
#define GRID_RIM_R  230   // 速度环外沿
#define GRID_RIM_W  14
#define GRID_RIM_A0 135   // 速度环起点角度和扫过的角度（0–60 km/h）
#define GRID_RIM_SW 270
#define GRID_Y1     198   // 速度格下沿
#define GRID_Y2     322   // 第二行下沿
#define GRID_MAX_Y  406   // 心率格区间色块下沿，下面是「最高」

// ---- 自行车 · cards（夜间圆角块） ----
#define CARD_RIM_R  230   // 踏频环
#define CARD_RIM_W  10
#define CARD_RIM_A0 135
#define CARD_RIM_SW 270
#define CARD_RAD    14
// 顶块：骑行时间或转向横幅
#define CT_X0 118
#define CT_X1 348
#define CT_Y0 50
#define CT_Y1 128
// 车速块
#define CS_X0 50
#define CS_X1 416
#define CS_Y0 136
#define CS_Y1 266
// 第三行三块
#define C3_Y0 274
#define C3_Y1 350
#define C3_X0 60
#define C3_W  110
#define C3_GAP 8
// 第四行两块
#define C4_Y0 358
#define C4_Y1 424
#define C4_X0 125
#define C4_W  104
#define C4_GAP 8

// ---- 自行车 · turn（白天转向卡） ----
#define TURN_Y      252   // 橙色转向卡下沿
#define TURN_Y2     378   // 速度/踏频格下沿

// ---- 自行车 · trip（骑行汇总列表） ----
#define TRIP_Y0     100
#define TRIP_ROW    60
#define TRIP_N      5

// ---- 汽车 · ring（色环） ----
#define RING_R0     150   // 粗色环内外半径
#define RING_R1     190
#define RING_ARC_R  204   // 转速弧外沿
#define RING_ARC_W  10
#define RING_ARC_A0 305
#define RING_ARC_SW 110
#define RING_A0     135   // 车速刻度 0–240
#define RING_SW     270

// ---- 汽车 · lcd ----
#define LCD_SEG_R   222
#define LCD_SEG_W   22
#define LCD_SEG_A0  160
#define LCD_SEG_SW  220
#define LCD_SEGS    22
#define LCD_BOX_X0  60
#define LCD_BOX_X1  406
#define LCD_BOX_D1  140   // 三栏分隔线 x：档位窄、转速宽
#define LCD_BOX_D2  300
#define LCD_BOX_Y0  238
#define LCD_BOX_Y1  316
#define LCD_PILL_Y0 400
#define LCD_PILL_Y1 436

// ---- 汽车 · split（诱导条） ----
#define SPLIT_Y     300   // 诱导区上沿
#define SPLIT_ARC_R  214
#define SPLIT_ARC_W  12
#define SPLIT_ARC_A0 165  // 车速弧 0–160 km/h
#define SPLIT_ARC_SW 210
