#pragma once
// 表盘列表在固件里的存取（docs/operation-logic.md 3.6）：每个模式一份用户定的列表，存 NVS（s3gate/dl0 dl1 dl2，
// 一字节一个注册下标）。手机 #SL 在 NimBLE 任务里写，界面任务读；清洗、默认列表、分类在 main/dials/dial_list.c。
#include <stdbool.h>

void dial_pref_init(void);               // 开机读 NVS（app_init 里，任何 load_dial 之前）
// 生效的列表拷进 out（至少 DLIST_MAX 字节），返回个数；*custom = 是不是用户定的（可传 NULL）
int dial_pref_get(int mode, unsigned char *out, bool *custom);
// 换成用户列表（n = 0 恢复默认）：清洗后存 NVS、代数加一。清洗后为空也算恢复默认
void dial_pref_set(int mode, const unsigned char *l, int n);
// 每改一次加一：界面任务看它变了就重新检查当前表盘、重建选择页
unsigned dial_pref_gen(void);
