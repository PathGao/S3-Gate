#!/usr/bin/env python3
# 把 tools/dial_codes.json（表盘编号表）转成 main/dials/dial_codes.c/.h，菜单选择页按「模式 + 注册序号」查编号和中文描述，
# 另外出两张顺序表（docs/operation-logic.md 3.1「翻页顺序」）：
#   主表盘按编号排（选择页翻页、顶部「21 / 71」计数都按它）；
#   左右滑一圈（表盘上左右滑换表盘）：主表盘按编号排，侧页挂在它在 registry.c 里的前一个主表盘后面，
#   注册表里最后一个侧页放在圈尾（也就是第一个主表盘的右边，右滑到）。它后面再注册的主表盘不影响这条，
#   新表盘只能加在表尾（已存的表盘列表按注册序号记）。
# 再出一张分类表（选择页上下滑换类、左右滑在类里翻）：按系列 groups 的顺序，每类里主表盘按编号排，
#   一个主表盘都没有的类（摩托的「侧页」）不出。
# 用法：python3 tools/gen_dial_codes.py
# 编号表里 "hidden": true 的表盘（并进别的表盘、不再单独给人选的，代码和注册位置都留着，序号不变）：
#   不进主表盘顺序、左右滑的圈和分类，选择页和 App 都看不到；固件里它的 side 是 DIAL_HIDDEN（app.h）。
# 编号表里 "beta": true 的表盘（上面还有项目没有数据来源，beta_why 写缺什么）：出一张 Beta 表（dial_beta），
#   仪表默认列表不放它们（main/dials/dial_list.c），App 表盘管理里归 Beta 分组。数据接齐删掉 beta、beta_why 就转正。
# 先对照 main/dials/registry.c：每个注册的表盘在编号表里恰好一条，名字、模式、fw_index（注册序号）都对得上，
# 编号表也没有多出来的条目；对不上就报错退出，不写文件。生成后要重跑中文字体（描述里的新汉字）。
import json, os, re, sys

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
table = json.load(open(os.path.join(root, "tools/dial_codes.json"), encoding="utf-8"))
reg = open(os.path.join(root, "main/dials/registry.c"), encoding="utf-8").read()

errs = []
# g_apps 里每行 {"名字", 颜色, 数组名, N(数组名)}，行序 = 模式号
apps = re.findall(r'\{\s*"[^"]*"\s*,\s*\w+\s*,\s*(\w+)\s*,\s*N\(\1\)\s*\}', reg)
if not apps:
    sys.exit("gen_dial_codes: registry.c 里没找到 g_apps 表")
regs = []   # regs[mode] = [名字（去掉 dial_ 前缀）...]
for arr in apps:
    m = re.search(r"static const dial_t \*const " + arr + r"\[\]\s*=\s*\{(.*?)\};", reg, re.S)
    if not m:
        sys.exit(f"gen_dial_codes: registry.c 里没找到数组 {arr}[]")
    regs.append(re.findall(r"&dial_(\w+)", m.group(1)))

series_mode = {s["id"]: s["mode"] for s in table["series"]}
seen_code, by_pos = set(), {}
for d in table["dials"]:
    c = d["code"]
    if c in seen_code:
        errs.append(f"{c}：编号重复")
    seen_code.add(c)
    if series_mode.get(d["series"]) != d["mode"] or not c.startswith(d["series"]):
        errs.append(f"{c}：系列 {d['series']} 和模式 {d['mode']} 对不上")
    mode, idx = d["mode"], d["fw_index"]
    if not 0 <= mode < len(regs):
        errs.append(f"{c}：模式 {mode} 不存在")
        continue
    if not 0 <= idx < len(regs[mode]):
        errs.append(f"{c} {d['name']}：fw_index {idx} 超出注册表（模式 {mode} 只有 {len(regs[mode])} 个）")
        continue
    if regs[mode][idx] != d["name"]:
        errs.append(f"{c}：编号表写 {d['name']} 在模式 {mode} 第 {idx} 位，注册表那里是 {regs[mode][idx]}")
    if (mode, idx) in by_pos:
        errs.append(f"{c}：和 {by_pos[(mode, idx)]['code']} 占同一个注册位置")
    by_pos[(mode, idx)] = d
    if '"' in d["desc"] or "\\" in d["desc"]:
        errs.append(f"{c}：描述里有引号或反斜杠")
    if d.get("beta") and (d["side"] or d.get("hidden") or not d.get("beta_why")):
        errs.append(f"{c}：beta 只给主表盘，且要写 beta_why")
for mode, names in enumerate(regs):
    for idx, n in enumerate(names):
        if (mode, idx) not in by_pos:
            errs.append(f"注册表模式 {mode} 第 {idx} 位 {n} 在编号表里没有")
if errs:
    print("gen_dial_codes: 编号表和固件注册表对不上：", file=sys.stderr)
    for e in errs:
        print("  " + e, file=sys.stderr)
    sys.exit(1)

# 顺序表：主表盘按编号；左右滑的圈再插进侧页
order = []   # order[mode] = [registry 下标...]，按编号
ring = []
for mode, names in enumerate(regs):
    hid = lambda i: by_pos[(mode, i)].get("hidden", False)
    mains = sorted((i for i in range(len(names)) if not by_pos[(mode, i)]["side"] and not hid(i)), key=lambda i: by_pos[(mode, i)]["code"])
    order.append(mains)
    r = list(mains)
    tail = []
    sides = [i for i in range(len(names)) if by_pos[(mode, i)]["side"] and not hid(i)]
    for i in sides:
        if i == sides[-1]:
            tail.append(i)
            continue
        prev = i - 1
        while prev >= 0 and prev not in r:
            prev -= 1
        r.insert(r.index(prev) + 1 if prev >= 0 else 0, i)
    ring.append(r + tail)

# 分类表：groups[mode] = [(类名, [registry 下标...])...]
groups = []
for mode, names in enumerate(regs):
    ser = next(s for s in table["series"] if s["mode"] == mode)
    gl = []
    for g in ser["groups"]:
        if '"' in g or "\\" in g:
            sys.exit(f"gen_dial_codes: 类名 {g} 里有引号或反斜杠")
        mem = [i for i in order[mode] if by_pos[(mode, i)]["group"] == g]
        if mem:
            gl.append((g, mem))
    for i in order[mode]:
        if by_pos[(mode, i)]["group"] not in ser["groups"]:
            sys.exit(f"gen_dial_codes: {by_pos[(mode, i)]['code']} 的类 {by_pos[(mode, i)]['group']} 不在系列 {ser['id']} 的 groups 里")
    groups.append(gl)

h = """#pragma once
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
"""
c = ["// 生成文件，别手改：python3 tools/gen_dial_codes.py（数据在 tools/dial_codes.json）",
     '#include "dial_codes.h"', "#include <stddef.h>", ""]
for mode, names in enumerate(regs):
    c.append(f"static const dial_code_t m{mode}[] = {{")
    for idx, n in enumerate(names):
        d = by_pos[(mode, idx)]
        c.append(f'    {{"{d["code"]}", "{d["desc"]}"}},   // {n}')
    c.append("};")
for mode in range(len(regs)):
    c.append(f"// {'、'.join(by_pos[(mode, i)]['code'] for i in order[mode])}")
    c.append(f"static const unsigned char o{mode}[] = {{{', '.join(map(str, order[mode]))}}};")
    c.append(f"// 左右滑：{'、'.join(by_pos[(mode, i)]['code'] for i in ring[mode])}")
    c.append(f"static const unsigned char r{mode}[] = {{{', '.join(map(str, ring[mode]))}}};")
for mode, names in enumerate(regs):
    bl = [i for i in range(len(names)) if by_pos[(mode, i)].get("beta")]
    c.append(f"// Beta：{'、'.join(by_pos[(mode, i)]['code'] + ' ' + by_pos[(mode, i)]['beta_why'] for i in bl) or '无'}")
    c.append(f"static const unsigned char b{mode}[] = {{{', '.join(['1' if i in bl else '0' for i in range(len(names))])}}};")
for mode, gl in enumerate(groups):
    c.append(f"// 分类：{'；'.join(g + ' ' + '、'.join(by_pos[(mode, i)]['code'] for i in mem) for g, mem in gl)}")
    c.append(f"static const char *const gn{mode}[] = {{{', '.join(chr(34) + g + chr(34) for g, _ in gl)}}};")
    starts, k = [], 0
    for _, mem in gl:
        starts.append(k)
        k += len(mem)
    starts.append(k)
    c.append(f"static const unsigned char gs{mode}[] = {{{', '.join(map(str, starts))}}};")
    c.append(f"static const unsigned char gd{mode}[] = {{{', '.join(str(i) for _, mem in gl for i in mem)}}};")
c += ["", "static const struct {",
      "    const dial_code_t *t; int n; const unsigned char *o; int on; const unsigned char *r; int rn;",
      "    const char *const *gn; int gc; const unsigned char *gs; const unsigned char *gd; const unsigned char *b;",
      "} s_modes[] = {"]
c += [f"    {{m{mode}, {len(names)}, o{mode}, {len(order[mode])}, r{mode}, {len(ring[mode])}, gn{mode}, {len(groups[mode])}, gs{mode}, gd{mode}, b{mode}}}," for mode, names in enumerate(regs)]
c += ["};", "",
      "static int mode_ok(int mode) { return mode >= 0 && mode < (int)(sizeof s_modes / sizeof s_modes[0]); }", "",
      "int dial_main_count(int mode) { return mode_ok(mode) ? s_modes[mode].on : 0; }", "",
      "int dial_main_at(int mode, int pos)",
      "{",
      "    if (!mode_ok(mode) || pos < 0 || pos >= s_modes[mode].on) return -1;",
      "    return s_modes[mode].o[pos];",
      "}", "",
      "int dial_main_pos(int mode, int dial)",
      "{",
      "    if (!mode_ok(mode)) return -1;",
      "    for (int i = 0; i < s_modes[mode].on; i++)",
      "        if (s_modes[mode].o[i] == dial) return i;",
      "    return -1;",
      "}", "",
      "int dial_ring_step(int mode, int dial, int dir)",
      "{",
      "    if (!mode_ok(mode)) return -1;",
      "    int n = s_modes[mode].rn;",
      "    for (int i = 0; i < n; i++)",
      "        if (s_modes[mode].r[i] == dial) return s_modes[mode].r[((i + (dir < 0 ? -1 : 1)) % n + n) % n];",
      "    return -1;",
      "}", "",
      "int dial_ring_count(int mode) { return mode_ok(mode) ? s_modes[mode].rn : 0; }", "",
      "int dial_ring_at(int mode, int pos)",
      "{",
      "    if (!mode_ok(mode) || pos < 0 || pos >= s_modes[mode].rn) return -1;",
      "    return s_modes[mode].r[pos];",
      "}", "",
      "int dial_beta(int mode, int dial)",
      "{",
      "    return mode_ok(mode) && dial >= 0 && dial < s_modes[mode].n ? s_modes[mode].b[dial] : 0;",
      "}", "",
      "int dial_group_count(int mode) { return mode_ok(mode) ? s_modes[mode].gc : 0; }", "",
      "const char *dial_group_name(int mode, int g)",
      "{",
      "    return mode_ok(mode) && g >= 0 && g < s_modes[mode].gc ? s_modes[mode].gn[g] : NULL;",
      "}", "",
      "int dial_group_size(int mode, int g)",
      "{",
      "    if (!mode_ok(mode) || g < 0 || g >= s_modes[mode].gc) return 0;",
      "    return s_modes[mode].gs[g + 1] - s_modes[mode].gs[g];",
      "}", "",
      "int dial_group_at(int mode, int g, int i)",
      "{",
      "    if (i < 0 || i >= dial_group_size(mode, g)) return -1;",
      "    return s_modes[mode].gd[s_modes[mode].gs[g] + i];",
      "}", "",
      "const dial_code_t *dial_code_get(int mode, int dial)",
      "{",
      "    if (mode < 0 || mode >= (int)(sizeof s_modes / sizeof s_modes[0])) return NULL;",
      "    if (dial < 0 || dial >= s_modes[mode].n) return NULL;",
      "    return &s_modes[mode].t[dial];",
      "}", ""]
for path, text in (("main/dials/dial_codes.h", h), ("main/dials/dial_codes.c", "\n".join(c))):
    with open(os.path.join(root, path), "w", encoding="utf-8") as f:
        f.write(text)
print(f"gen_dial_codes: {sum(map(len, regs))} 个表盘 → main/dials/dial_codes.c/.h")
