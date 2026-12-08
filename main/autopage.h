#pragma once
// 自动切页和手动操作谁优先（docs/operation-logic.md 第 7 节 P1–P5）。纯逻辑，主机上测 test/test_autopage.c，
// tools/preview.sh --replay 也跑它（日志里 ;@menu 1 / ;@menu 0 / ;@touch 模拟菜单开关和碰屏）。
//   P1 菜单开着不自动切页；菜单超时回表盘后还在坡上，照常切到爬坡页
//   P2 手动操作过（滑、长按回菜单、菜单里选表盘）这一段不再自动切回
//   P3 刚碰过屏幕（3 秒内）不切，等 3 秒没碰再切
//   P5 侧页自动回主表盘：菜单开着、刚碰过屏都不拽
// P4（手机 #SM/#SD 菜单开着也执行）在 app.c 的 apply_requests。
#include <stdbool.h>
#include <stdint.h>

#define AUTOPAGE_TOUCH_MS 3000     // P3
#define AUTOPAGE_SUMMIT_MS 10000   // 登顶后在爬坡页留 10 秒（docs/free-climb.md 4.9）

// 现在能不能自动切页：菜单关着、没有弹出层、离最近一次碰屏 3 秒以上
bool autopage_may(bool menu_open, bool popup, int64_t now_ms, int64_t touch_ms);

// 爬坡自动切页：坡起点切到爬坡页并记住原表盘，登顶 10 秒后或爬坡结束切回。
// 起点那一刻不能切（P1、P3）就记着，等能切了、还在坡上再切；回去同理
typedef struct {
    uint8_t prev;      // 上一拍的 climb_state
    bool armed;        // 这段坡还该切过去
    bool back;         // 该切回去了
    int ret;           // 自动切过来之前的表盘，-1 = 不是自动切过来的
    int64_t summit_ms;
} autopage_climb_t;

enum { AUTOPAGE_NONE, AUTOPAGE_TO_CLIMB, AUTOPAGE_BACK };

void autopage_climb_reset(autopage_climb_t *c);
// 手动操作过（P2）：这段坡不再自动切过去，也不再切回
void autopage_climb_manual(autopage_climb_t *c);
// 每拍调一次。st：climb_state（数据过期时传 0）；bike：在自行车模式；cur：当前表盘（菜单开着时是进菜单前那个）；
// climb：爬坡页下标（-1 没有）；main：当前是主表盘（不是侧页）；may：autopage_may 的结果。
// 返回 AUTOPAGE_TO_CLIMB（切到 climb）或 AUTOPAGE_BACK（切到 *to），调用方照做
int autopage_climb_step(autopage_climb_t *c, uint8_t st, int64_t now_ms, bool bike, int cur, int climb, bool main,
                        bool may, int *to);

// 侧页自动回主表盘：天气页导航中看 15 秒或快到路口就回；
// 音乐页快到路口且已看了 3 秒才回。side 同 dial_t.side（1 音乐 2 天气），on_ms 进侧页多久了
bool autopage_side_return(int side, bool nav, bool near_turn, int64_t on_ms, bool may);
