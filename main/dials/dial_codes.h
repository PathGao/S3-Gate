#pragma once
// 生成文件，别手改：python3 tools/gen_dial_codes.py（数据在 tools/dial_codes.json）
// 表盘系列编号（C01、M03、B05）和中文短描述，按「模式 + registry.c 里的下标」查
typedef struct {
    const char *code;
    const char *desc;
} dial_code_t;

// 越界返回 NULL
const dial_code_t *dial_code_get(int mode, int dial);

// 主表盘按编号排（侧页不算）：共几个、第 pos 个的注册下标（越界 -1）、注册下标 dial 排第几（侧页或越界 -1）
int dial_main_count(int mode);
int dial_main_at(int mode, int pos);
int dial_main_pos(int mode, int dial);
// 左右滑一圈：从 dial 往 dir（1 下一个、-1 上一个）走一步，返回注册下标；dial 不在圈里返回 -1
int dial_ring_step(int mode, int dial, int dir);

// 选择页分类（tools/dial_codes.json 系列的 groups，只含主表盘，没有主表盘的类不算）：
// 几类、第 g 类的名字（越界 NULL）、第 g 类有几个、第 g 类第 i 个的注册下标（越界 -1）。类里按编号排
int dial_group_count(int mode);
const char *dial_group_name(int mode, int g);
int dial_group_size(int mode, int g);
int dial_group_at(int mode, int g, int i);

// 左右滑一圈的全部表盘（主表盘 + 侧页，按圈里的顺序）：共几个、第 pos 个的注册下标（越界 -1）
int dial_ring_count(int mode);
int dial_ring_at(int mode, int pos);
// Beta 表盘（编号表 beta: true，上面还有项目没有数据来源）：仪表默认列表不放（dial_list.c）
int dial_beta(int mode, int dial);
