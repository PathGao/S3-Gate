#include "menu.h"
#include "app.h"
#include "uk.h"
#include "logo.h"
#include "thumb.h"
#include "mode.h"
#include "dial_codes.h"
#include "pick_nav.h"
#include "dial_list.h"
#include "dial_pref.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- 主页 ----
// 标志放大 1.4 倍画在中间偏上，下面一行当前模式（开机倒数时写「3 秒后进入摩托」），再一行提示
#define HOME_K   1400
#define HOME_Y   205              // 旋臂中心
#define RING_R   62               // 当前模式图标外圈
#define HOME_NAME_Y 346
#define HOME_HINT_Y 386

static lv_obj_t *s_ring, *s_name;
static int s_home_mode;

static void home_draw(lv_event_t *e)
{
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    logo_paint(lv_event_get_layer(e), a.x1 + UK_C, a.y1 + HOME_Y, HOME_K);
}

void menu_home_create(lv_obj_t *parent, int cur_mode)
{
    s_home_mode = cur_mode;
    lv_obj_t *bg = uk_box(parent, UK_W, UK_W, 0, 0x000000, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_add_event_cb(bg, home_draw, LV_EVENT_DRAW_MAIN, NULL);
    s_ring = NULL;
    if (cur_mode >= 0 && cur_mode < g_app_count) {
        int dx, dy;
        logo_icon(cur_mode, HOME_K, &dx, &dy);
        s_ring = uk_arc(parent, RING_R, 5, 270, 360, 0x333333, g_apps[cur_mode].color);
        lv_obj_set_style_arc_rounded(s_ring, true, LV_PART_INDICATOR);
        lv_obj_align(s_ring, LV_ALIGN_CENTER, dx, HOME_Y - UK_C + dy);
        uk_arc_set(s_ring, 1000);
    }
    s_name = uk_label(parent, &font_cnb_24, 0xFFFFFF, LV_ALIGN_TOP_MID, 0, HOME_NAME_Y);
    lv_label_set_text(s_name, cur_mode >= 0 && cur_mode < g_app_count ? g_apps[cur_mode].name : "S3-Gate");
    lv_label_set_text(uk_label(parent, &font_cn_20, 0x8A8F94, LV_ALIGN_TOP_MID, 0, HOME_HINT_Y), "点一种车");
}

void menu_home_countdown(int permille, int secs)
{
    if (s_ring) uk_arc_set(s_ring, secs < 0 ? 1000 : LV_CLAMP(0, permille, 1000));
    if (s_home_mode < 0 || s_home_mode >= g_app_count) return;
    if (secs < 0) uk_text(s_name, "%s", g_apps[s_home_mode].name);
    else uk_text(s_name, "%d 秒后进入%s", secs, g_apps[s_home_mode].name);
}

int menu_home_hit(int x, int y) { return logo_hit(x - UK_C, y - HOME_Y); }

// ---- 表盘选择页 ----
// 两层：上下滑换类（tools/dial_codes.json 系列里的 group，如汽车的「时钟」「罗盘」），左右滑在类里一个个翻，
// 到头回弹不循环。中间一个直径 200 的大预览，左右露出类里前后两个的一半（被圆边切掉）。
// 顶部「类名  3/11」，预览下面编号 + 中文描述。有两套以上配色时再往下是一排配色圆点和「配色 2/3 >」胶囊按钮：
// 点胶囊换下一套（到头回第一套），点圆点直接跳到那一套；配色在离开选择页时才存（app.c）。
// 右边沿一列竖条 = 第几类（上下滑），底边一排圆点 = 类里第几个（左右滑）。形状不同，免得两排连成一条弧。
// 只建 5 个预览位：当前、左右邻居、上下两类各一个（上下两个只在竖着拖时显示），预览图缓存正好 5 张。
// 竖直位置和配色热区的数在 main/dials/pick_nav.h（主机上测热区大小、和底边分页点的间距）。
#define PICK_Y    164             // 中间预览圆心（预览 64–264）
#define PICK_SIDE 212             // 左右邻居圆心离中间的水平距离 = 横着翻一页
#define PICK_VERT 250             // 上下类的预览离中间的竖直距离 = 竖着翻一页
#define TITLE_Y   22
#define NAME_Y    274
#define NAME_W    380             // 描述一行最宽（最宽的 C11 是 303 px）
#define SIDE_OPA  LV_OPA_40       // 邻居压暗，一看就知道中间那个是选中的
#define PG_CAT_DEG 8              // 右边类条的间隔（度）：10 类占 -36°..36°
#define DRAG_SLOP 16              // 拖过 16 px 才认方向、开始跟手（点按要 < 36 px，见 gesture.h）
#define FLASH_MS  120             // 点配色后胶囊亮一下

enum { SL_C, SL_L, SL_R, SL_U, SL_D, SL_N };
static const int SL_X[SL_N] = {0, -PICK_SIDE, PICK_SIDE, 0, 0};
static const int SL_Y[SL_N] = {0, 0, 0, -PICK_VERT, PICK_VERT};

static lv_obj_t *s_title, *s_img[SL_N], *s_ph[SL_N], *s_nm, *s_cap, *s_cap_txt, *s_pdots, *s_cat, *s_idx;
static lv_timer_t *s_flash;
static int s_mode, s_dial, s_sl_dial[SL_N];
static pick_tab_t s_tab;
static pick_pos_t s_p;
static unsigned char s_mem[PICK_MAX_G];   // 每类上次停在第几个：上下滑回来还在那里
static bool s_live;                       // 选择页还在（容器删掉后动画、点按都不再碰对象）

// 拖动：s_axis 0 = 还没认方向，1 = 横，2 = 竖；s_off 是画面现在偏了多少（往右、往下为正）
static int s_axis, s_off, s_flip;
static bool s_anim;
#define HIST_N 6
static struct { int64_t ms; int d; } s_hist[HIST_N];
static int s_hn;

static bool is_main(int mode, int dial) { return g_apps[mode].dials[dial]->side == DIAL_MAIN; }

static int pal_n(const dial_t *d) { return d->pal && d->pal_n >= 2 ? d->pal_n : 0; }
static int pal_of(const dial_t *d) { return pal_n(d) ? *d->pal : 0; }

// 编号表（dial_codes.c）和注册表的主表盘对得上：只放表盘列表里的主表盘（docs/operation-logic.md 3.6），
// 没定过列表按编号表分类（3.1），定过按用户的顺序连着的同一类合成一段。
// 固件里总是对得上；tools/try_dial.sh 只登记一个表盘时对不上，退回注册顺序、只有一类
static void build_tab(int mode)
{
    int n = 0;
    unsigned char d[PICK_MAX_N];
    for (int k = 0; k < g_apps[mode].dial_count && n < PICK_MAX_N; k++)
        if (is_main(mode, k)) d[n++] = (unsigned char)k;
    if (n > 0 && dial_main_count(mode) == n) {
        unsigned char l[DLIST_MAX];
        bool custom;
        int ln = dial_pref_get(mode, l, &custom);
        dlist_pick_tab(&s_tab, mode, l, ln, custom, g_apps[mode].name);
        if (s_tab.ng > 0) return;
    }
    pick_tab_flat(&s_tab, g_apps[mode].name, d, n);
}

static int page_len(void) { return s_axis == 2 ? PICK_VERT : PICK_SIDE; }
static bool can_dir(int dir) { return s_axis == 2 ? pick_can(&s_tab, s_p, dir, 0) : pick_can(&s_tab, s_p, 0, dir); }

// 停在 p 时 5 个预览位各放哪个表盘（-1 = 空）
static void slots_at(pick_pos_t p, int dial[SL_N])
{
    pick_pos_t at[SL_N] = {p, {p.g, p.i - 1}, {p.g, p.i + 1}, {p.g - 1, 0}, {p.g + 1, 0}};
    for (int k = SL_U; k <= SL_D; k++)
        if (at[k].g >= 0 && at[k].g < s_tab.ng) at[k].i = s_mem[at[k].g];
    for (int k = 0; k < SL_N; k++) dial[k] = pick_dial(&s_tab, at[k]);
}

// 每个预览位放哪个表盘：先把还在缓存里的标成用过，再解码没命中的，新解码只挤掉这次用不到的
static void slots_assign(void)
{
    slots_at(s_p, s_sl_dial);
    const lv_image_dsc_t *img[SL_N] = {0};
    for (int k = 0; k < SL_N; k++) {
        int d = s_sl_dial[k];
        if (d >= 0) img[k] = thumb_cached(s_mode, d, pal_of(g_apps[s_mode].dials[d]));
    }
    for (int k = 0; k < SL_N; k++) {
        int d = s_sl_dial[k];
        if (d < 0 || img[k]) continue;
        img[k] = thumb_get(s_mode, d, pal_of(g_apps[s_mode].dials[d]));
    }
    for (int k = 0; k < SL_N; k++) {
        int d = s_sl_dial[k];
        if (d < 0) continue;
        if (img[k]) lv_image_set_src(s_img[k], img[k]);
        else uk_text(lv_obj_get_child(s_ph[k], 0), "%s", g_apps[s_mode].dials[d]->name);
        lv_obj_set_user_data(s_img[k], (void *)img[k]);
    }
}

// 按 s_axis、s_off 摆预览位，算淡入淡出
static void apply(void)
{
    int ox = s_axis == 1 ? s_off : 0, oy = s_axis == 2 ? s_off : 0;
    for (int k = 0; k < SL_N; k++) {
        int d = s_sl_dial[k];
        bool on = d >= 0 && (k <= SL_R || s_axis == 2);
        bool has = on && lv_obj_get_user_data(s_img[k]) != NULL;
        uk_show(s_img[k], has);
        uk_show(s_ph[k], on && !has);
        if (!on) continue;
        int x = SL_X[k] + ox, y = SL_Y[k] + oy;
        // 离中间越远越暗：正中 100%，一页远 40%
        int fx = abs(x) * 1000 / PICK_SIDE, fy = abs(y) * 1000 / PICK_VERT;
        int f = LV_MIN(1000, LV_MAX(fx, fy));
        lv_opa_t opa = (lv_opa_t)(LV_OPA_COVER - (LV_OPA_COVER - SIDE_OPA) * f / 1000);
        lv_obj_t *o = has ? s_img[k] : s_ph[k];
        lv_obj_align(o, LV_ALIGN_CENTER, x, PICK_Y - UK_C + y);
        if (has) lv_obj_set_style_image_opa(o, opa, 0);
        else lv_obj_set_style_opa(o, opa, 0);
    }
    // 文字和配色控件跟着淡出：拖到半页看不见，停下来换成新的再亮起来
    int half = page_len() / 2;
    lv_opa_t t = (lv_opa_t)(LV_OPA_COVER - LV_OPA_COVER * LV_MIN(half, abs(s_off)) / half);
    lv_obj_t *low[] = {s_nm, s_cap, s_title};
    for (size_t k = 0; k < sizeof low / sizeof low[0]; k++) lv_obj_set_style_opa(low[k], t, 0);
    // 配色圆点的容器是全屏的：给容器设透明度会让整屏重画，所以一个个点设（点不重叠，看起来一样）
    for (uint32_t k = 0; k < lv_obj_get_child_count(s_pdots); k++) lv_obj_set_style_opa(lv_obj_get_child(s_pdots, k), t, 0);
}

// 沿圆边摆一列标记：n 个，以 mid 度为中心、间隔 step 度（LVGL 角度，0° 右、90° 下），第 0 个在 mid - (n-1)/2·step。
// bar：竖条（类），否则圆点（类里第几个）。当前那个大一号、用模式色，其余灰；带 2 px 黑边，压在邻居预览上也看得清
static void pg_marks(lv_obj_t *box, int n, int cur, int mid, int step, bool bar)
{
    lv_obj_clean(box);
    if (n < 2) return;
    for (int k = 0; k < n; k++) {
        int a = mid - (n - 1) * step / 2 + k * step;
        a = (a % 360 + 360) % 360;
        int x = UK_C + lv_trigo_cos((int16_t)a) * PICK_PG_R / LV_TRIGO_SIN_MAX;
        int y = UK_C + lv_trigo_sin((int16_t)a) * PICK_PG_R / LV_TRIGO_SIN_MAX;
        bool on = k == cur;
        int w = bar ? (on ? 8 : 6) : (on ? 12 : 8), h = bar ? (on ? 22 : 14) : w;
        lv_obj_t *m = uk_box(box, w + 4, h + 4, LV_RADIUS_CIRCLE, on ? g_apps[s_mode].color : 0x8A8F94, 0,
                             LV_ALIGN_TOP_LEFT, x - w / 2 - 2, y - h / 2 - 2);
        lv_obj_set_style_border_color(m, lv_color_hex(0x000000), 0);
        lv_obj_set_style_border_width(m, 2, 0);
    }
}

// 配色：一排圆点（当前那套实心白、大一号，其余灰圈）+ 胶囊「配色 2/3 >」。只有一套配色的表盘两样都不显示
static void pal_draw(const dial_t *d)
{
    int n = pal_n(d);
    uk_show(s_cap, n > 0);
    uk_show(s_pdots, n > 0);
    lv_obj_clean(s_pdots);
    if (!n) return;
    uk_text(s_cap_txt, "配色 %d/%d", *d->pal + 1, n);
    int seg = pick_pal_seg(n);
    for (int p = 0; p < n; p++) {
        bool on = p == *d->pal;
        int r = on ? 8 : 6;
        int cx = UK_C - seg * n / 2 + seg * p + seg / 2;
        lv_obj_t *dot = uk_dot(s_pdots, r, on ? 0xFFFFFF : 0x000000, LV_ALIGN_TOP_LEFT, cx - r, PICK_PAL_DOTS_Y - r);
        lv_obj_set_style_border_color(dot, lv_color_hex(on ? 0xFFFFFF : 0x8A8F94), 0);
        lv_obj_set_style_border_width(dot, 2, 0);
    }
}

static void pick_draw(void)
{
    s_dial = pick_dial(&s_tab, s_p);
    int n = pick_size(&s_tab, s_p.g);
    const char *g = s_tab.name[s_p.g] ? s_tab.name[s_p.g] : g_apps[s_mode].name;
    if (n > 1) uk_text(s_title, "%s  %d/%d", g, s_p.i + 1, n);
    else uk_text(s_title, "%s", g);
    slots_assign();
    const dial_t *d = g_apps[s_mode].dials[s_dial];
    const dial_code_t *c = dial_code_get(s_mode, s_dial);
    if (c) uk_text(s_nm, "%s %s", c->code, c->desc);
    else uk_text(s_nm, "%s", d->name);
    pg_marks(s_cat, s_tab.ng, s_p.g, 0, PG_CAT_DEG, true);        // 右边：第 0 类在上
    pg_marks(s_idx, n <= PICK_IDX_MAX ? n : 0, s_p.i, 90, -PICK_IDX_DEG, false);   // 底边：第 0 个在左；超过 14 个（用户列表段太多、退成一段）只看顶部计数
    pal_draw(d);
    apply();
}

// 动画走完（或被打断）：翻了页就换位置、重摆
static void settle(void)
{
    s_anim = false;
    if (s_flip) {
        s_p = s_axis == 2 ? pick_step(&s_tab, s_p, s_flip, 0, s_mem) : pick_step(&s_tab, s_p, 0, s_flip, s_mem);
        s_mem[s_p.g] = (unsigned char)s_p.i;
    }
    s_flip = 0;
    s_axis = 0;
    s_off = 0;
    pick_draw();
}

static void anim_cb(void *var, int32_t v)
{
    (void)var;
    if (!s_live) return;
    s_off = v;
    apply();
}

static void anim_done(lv_anim_t *a)
{
    (void)a;
    if (s_live && s_anim) settle();
}

// 正在吸附：直接跳到终点
static void anim_finish(void)
{
    if (!s_anim) return;
    lv_anim_delete(&s_off, anim_cb);
    settle();
}

// 从 s_off 滑到 dir 那一页（0 = 弹回原位）
static void anim_to(int dir)
{
    s_flip = dir;
    int to = -dir * page_len();
    if (to == s_off) {
        settle();
        return;
    }
    s_anim = true;
    // 要翻页：翻过去以后新露出来的预览，趁吸附动画这 0.1–0.25 秒在核 0 上先解码，settle 时不再卡一下
    if (dir) {
        pick_pos_t p = s_axis == 2 ? pick_step(&s_tab, s_p, dir, 0, s_mem) : pick_step(&s_tab, s_p, 0, dir, s_mem);
        int d[SL_N];
        slots_at(p, d);
        for (int k = 0; k < SL_N; k++)
            if (d[k] >= 0) thumb_prefetch(s_mode, d[k], pal_of(g_apps[s_mode].dials[d[k]]));
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &s_off);
    lv_anim_set_exec_cb(&a, anim_cb);
    lv_anim_set_values(&a, s_off, to);
    lv_anim_set_duration(&a, 90 + (uint32_t)abs(to - s_off) * 160 / (uint32_t)page_len());   // 剩得越多走得越久，最多 250 ms
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, anim_done);
    lv_anim_start(&a);
}

// 胶囊的两种样子：平时深灰底灰边，按下亮一下（浅底白边）
static void cap_style(bool lit)
{
    lv_obj_set_style_bg_color(s_cap, lv_color_hex(lit ? 0x4A525A : 0x1E2226), 0);
    lv_obj_set_style_border_color(s_cap, lv_color_hex(lit ? 0xFFFFFF : 0x8A8F94), 0);
}

static void flash_end(lv_timer_t *t)
{
    (void)t;
    s_flash = NULL;   // 只跑一次，LVGL 自己删
    if (s_live) cap_style(false);
}

static void pick_deleted(lv_event_t *e)
{
    (void)e;
    s_live = false;
    s_anim = false;
    lv_anim_delete(&s_off, anim_cb);
    if (s_flash) lv_timer_delete(s_flash);
    s_flash = NULL;
    thumb_free_all();   // 5 张预览图约 400 KB PSRAM，离开选择页就还回去
}

void menu_pick_create(lv_obj_t *parent, int mode, int dial)
{
    s_mode = mode;
    build_tab(mode);
    s_p = pick_start(&s_tab, dial >= 0 && dial < g_apps[mode].dial_count && is_main(mode, dial) ? dial : -1);
    for (int g = 0; g < PICK_MAX_G; g++) s_mem[g] = 0;
    s_mem[s_p.g] = (unsigned char)s_p.i;
    s_axis = s_off = s_flip = 0;
    s_anim = false;
    s_live = true;
    s_flash = NULL;
    lv_obj_t *bg = uk_box(parent, UK_W, UK_W, 0, 0x000000, 0, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_add_event_cb(bg, pick_deleted, LV_EVENT_DELETE, NULL);
    for (int i = 0; i < SL_N; i++) {
        s_img[i] = lv_image_create(parent);
        lv_obj_remove_flag(s_img[i], LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(s_img[i], THUMB_PX, THUMB_PX);
        s_ph[i] = uk_dot(parent, THUMB_PX / 2, 0x16191C, LV_ALIGN_CENTER, 0, 0);
        lv_obj_set_style_border_color(s_ph[i], lv_color_hex(0x3A3F44), 0);
        lv_obj_set_style_border_width(s_ph[i], 2, 0);
        uk_label(s_ph[i], &font_cnb_24, 0x8A8F94, LV_ALIGN_CENTER, 0, 0);
    }
    // 中间预览外面一圈细环，标明「点这里进入」；拖动时环不动，预览从环里滑过
    lv_obj_t *frame = uk_arc(parent, THUMB_PX / 2 + 6, 3, 0, 360, 0x5A6066, 0x5A6066);
    lv_obj_align(frame, LV_ALIGN_CENTER, 0, PICK_Y - UK_C);
    s_title = uk_label(parent, &font_cnb_24, 0xFFFFFF, LV_ALIGN_TOP_MID, 0, TITLE_Y);
    s_nm = uk_label(parent, &font_cnb_24, 0xFFFFFF, LV_ALIGN_TOP_MID, 0, NAME_Y);
    lv_label_set_long_mode(s_nm, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_max_width(s_nm, NAME_W, 0);
    lv_obj_set_style_text_align(s_nm, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t **full[] = {&s_cat, &s_idx, &s_pdots};
    for (int k = 0; k < 3; k++) {   // 分页点、配色圆点的容器：全屏、透明、不接触摸
        *full[k] = lv_obj_create(parent);
        lv_obj_remove_style_all(*full[k]);
        lv_obj_remove_flag(*full[k], LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(*full[k], UK_W, UK_W);
    }
    // 胶囊：圆角、2 px 边、深灰底，里面「配色 2/3」+ 一个往右的箭头（font_cnb_24 没有 ›，箭头用 LVGL 自带的符号字）
    s_cap = uk_box(parent, PICK_PAL_CAP_W, PICK_PAL_CAP_H, LV_RADIUS_CIRCLE, 0x1E2226, 0x8A8F94, LV_ALIGN_TOP_MID, 0,
                   PICK_PAL_CAP_Y);
    lv_obj_set_flex_flow(s_cap, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_cap, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(s_cap, 10, 0);
    s_cap_txt = uk_label(s_cap, &font_cnb_24, 0xFFFFFF, LV_ALIGN_DEFAULT, 0, 0);
    lv_label_set_text(uk_label(s_cap, &lv_font_montserrat_20, 0xFFFFFF, LV_ALIGN_DEFAULT, 0, 0), LV_SYMBOL_RIGHT);
    cap_style(false);
    pick_draw();
}

int menu_pick_mode(void) { return s_mode; }
int menu_pick_dial(void) { return s_dial; }

void menu_pick_step(int dir)
{
    anim_finish();
    s_axis = 0;
    s_off = 0;
    int di = dir < 0 ? -1 : 1;
    if (!pick_can(&s_tab, s_p, 0, di)) return;
    s_p = pick_step(&s_tab, s_p, 0, di, s_mem);
    s_mem[s_p.g] = (unsigned char)s_p.i;
    pick_draw();
}

void menu_pick_step_group(int dir)
{
    anim_finish();
    s_axis = 0;
    s_off = 0;
    int dg = dir < 0 ? -1 : 1;
    if (!pick_can(&s_tab, s_p, dg, 0)) return;
    s_p = pick_step(&s_tab, s_p, dg, 0, s_mem);
    pick_draw();
}

void menu_pick_refresh(void)
{
    if (!s_anim) pick_draw();   // 正在吸附：等它停下（settle 里会重画）
}

int menu_pick_pal_next(void)
{
    const dial_t *d = g_apps[s_mode].dials[s_dial];
    return pal_n(d) ? pick_pal_next(*d->pal, d->pal_n) : 0;
}

void menu_pick_flash(void)
{
    if (!s_live) return;
    cap_style(true);
    if (s_flash) lv_timer_reset(s_flash);
    else {
        s_flash = lv_timer_create(flash_end, FLASH_MS, NULL);
        lv_timer_set_repeat_count(s_flash, 1);
    }
}

void menu_pick_press(void)
{
    anim_finish();
    s_axis = 0;
    s_off = 0;
    s_hn = 0;
}

void menu_pick_drag(int dx, int dy, int64_t ms)
{
    if (s_anim) return;
    if (!s_axis) {
        if (abs(dx) < DRAG_SLOP && abs(dy) < DRAG_SLOP) return;
        s_axis = abs(dx) >= abs(dy) ? 1 : 2;
        s_hn = 0;
    }
    int d = s_axis == 1 ? dx : dy;
    d = d > DRAG_SLOP ? d - DRAG_SLOP : d < -DRAG_SLOP ? d + DRAG_SLOP : 0;   // 认方向那段不算，免得一跳
    if (s_hn == HIST_N) {
        memmove(&s_hist[0], &s_hist[1], sizeof s_hist[0] * (HIST_N - 1));
        s_hn--;
    }
    s_hist[s_hn].ms = ms;
    s_hist[s_hn].d = d;
    s_hn++;
    s_off = pick_follow(d, page_len(), can_dir(1), can_dir(-1));
    apply();
}

bool menu_pick_dragging(void) { return s_axis != 0; }

void menu_pick_release(int64_t ms)
{
    if (!s_axis || s_anim || !s_hn) {
        if (s_axis && !s_anim) anim_to(0);
        return;
    }
    // 松手速度：最近 80 ms 里最早那个点到最后一个点
    int last = s_hn - 1, first = last;
    while (first > 0 && ms - s_hist[first - 1].ms <= 80) first--;
    int v = 0;
    int64_t dt = s_hist[last].ms - s_hist[first].ms;
    if (dt > 0) v = (int)((s_hist[last].d - s_hist[first].d) * 1000 / dt);
    if (ms - s_hist[last].ms > 80) v = 0;   // 停住了一会才松手
    anim_to(pick_flip(s_hist[last].d, v, page_len(), can_dir(1), can_dir(-1)));
}

void menu_pick_cancel(void)
{
    if (s_axis && !s_anim) anim_to(0);
}

// 热区：中间预览（连下面名字那行）= 进入；配色圆点那排按段 = 跳到那一套；胶囊外扩 12 px = 下一套；
// 两边 = 类里前一个、后一个（到头不算）；底边分页点那一带不算
int menu_pick_hit(int x, int y)
{
    int dx = x - UK_C, dy = y - PICK_Y;
    if (dx * dx + dy * dy <= (THUMB_PX / 2) * (THUMB_PX / 2)) return MENU_HIT_ENTER;
    int n = pal_n(g_apps[s_mode].dials[s_dial]);
    if (n && y >= PICK_PAL_DOTS_Y0 && y < PICK_PAL_HIT_Y0) {
        int k = pick_pal_dot_at(dx, n);
        if (k >= 0) return MENU_HIT_PAL_DOT + k;
    }
    if (n && y >= PICK_PAL_HIT_Y0 && y < PICK_PAL_HIT_Y1 && abs(dx) < PICK_PAL_HIT_HW) return MENU_HIT_PAL;
    if (y >= PICK_Y + THUMB_PX / 2 && y < PICK_PAL_DOTS_Y0 && abs(dx) < THUMB_PX / 2) return MENU_HIT_ENTER;   // 名字那行
    if (y >= PICK_PAL_DOTS_Y0) return MENU_HIT_NONE;
    if (dx <= -THUMB_PX / 2) return pick_can(&s_tab, s_p, 0, -1) ? MENU_HIT_PREV : MENU_HIT_NONE;
    if (dx >= THUMB_PX / 2) return pick_can(&s_tab, s_p, 0, 1) ? MENU_HIT_NEXT : MENU_HIT_NONE;
    return MENU_HIT_NONE;
}
