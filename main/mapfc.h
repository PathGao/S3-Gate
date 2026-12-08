#pragma once
// 'M' type 5 全彩地图帧（docs/motonav-protocol.md 2.15「type 5」）：手机按仪表当前地图表盘的视角（G,MS）画好的车头朝上的图。
// 两种格式：fmt 1 是 8 位调色板（手机按表盘换好色，老 App）；fmt 2 是每像素 4 位的语义类别（地面、道路、楼顶……，
// MAPFC_C_*），颜色由表盘自己的 16 色调色板定（A1、A2），一帧所有配色通用。两边都新（能力位 15）才走 fmt 2。
// 这里只管解析、解压、能不能用、屏幕到图片的换算、新旧两帧（A8）、四色底图什么时候放掉和要回来（A4）；
// 纯 C，主机上测（test/test_mapfc.c）。
// 解压：固件用 ROM 里的 tinfl，主机用 zlib。
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MAPFC_FMT_IDX8_DEFLATE 1
#define MAPFC_FMT_CLS4_DEFLATE 2    // 4 位类别，按 16×16 分块的顺序排、两个像素一字节（低 4 位在前），raw deflate
// 8 位混色下标，按 16×16 分块的顺序排、一个像素一字节，raw deflate。头后面带 ncol 条混色表，每条 2 字节：
// 第一字节低 4 位类别 a、高 4 位类别 b，第二字节 t = b 占多少（0–255）。纯色 t = 0。颜色仍由表盘调色板定（同 fmt 2），
// 边上的像素记成两类按比例混，路边、楼边、路线边保住高德截图的抗锯齿（fmt 2 只有「正当中」一档过渡，斜边起台阶）
#define MAPFC_FMT_MIX8_DEFLATE 3
// fmt 2、3 颜色都由表盘定（视角号比 tok、换配色不用重出、能当过渡帧、能留上一帧）
static inline bool mapfc_classy(uint8_t fmt) { return fmt == MAPFC_FMT_CLS4_DEFLATE || fmt == MAPFC_FMT_MIX8_DEFLATE; }
#define MAPFC_HDR_MIN 44             // 现在的头长；头里的 hdr_len 可以更大（以后往头的末尾加字段），多出来的跳过
#define MAPFC_MAX_SIDE 640
#define MAPFC_MAX_PX (640 * 512)     // 解开后最多 320 KB（每像素 1 字节）
#define MAPFC_MAX_BYTES (192 * 1024) // 一份载荷上限
#define MAPFC_MAX_AGE_MS 30000       // 这么久没收到新帧就回退到四色底图（手机静止时每 15 s 也重出一帧）

typedef struct {
    uint8_t fmt;
    uint16_t tok;            // fmt 1：手机画这帧时照的样式号（G,MS 的第一项），和表盘当前样式号相等才画；
                             // fmt 2：视角号（只算位置、比例尺、路线宽这些，不算颜色，s3ext_mapstyle_gtok），换配色不变
    uint16_t frame;          // 坐标系编号，和 #p 的比相等
    int32_t x_dm, y_dm;      // 锚点（车）平面坐标，分米，同 #p
    int32_t lat_e7, lon_e7;  // 锚点 WGS-84，只记录
    uint16_t brg_x10;        // 图片向上方向的方位角，0.1°，正北 0 顺时针
    uint16_t mmx, mmy;       // 锚点处每像素地面毫米：横向、纵向（俯视时相等，倾斜时纵向大）
    uint16_t zoom_x100;      // 只记录
    uint8_t tilt;            // 镜头倾角（度），只记录
    uint8_t flags;           // bit0 图上画了路线
    uint16_t w, h;           // 图片宽高
    uint16_t au, av;         // 锚点在图片里的像素位置
    uint16_t ncol;           // fmt 1：调色板颜色数 1–256；fmt 2：类别数 1–16；fmt 3：混色表条数 1–256（下标都要小于它）
    const uint8_t *pal;      // fmt 1：ncol × RGB565 小端；fmt 3：ncol × 2 字节混色表（都指向载荷里）；fmt 2：NULL
    const uint8_t *z;        // raw deflate
    size_t zn;
} mapfc_head_t;

// 语义类别（fmt 2 每个像素的值，协议 2.15「全彩帧的类别」）。颜色见 uk_map.c fc_pal：从表盘的四色、路线色和楼块色来
enum {
    MAPFC_C_GROUND = 0,      // 街区地面
    MAPFC_C_ROAD_MINOR,      // 支路
    MAPFC_C_ROAD,            // 普通道路
    MAPFC_C_ROAD_MAIN,       // 主路、快速路
    MAPFC_C_ROAD_EDGE,       // 路边过渡（地面和道路之间那一圈抗锯齿像素）
    MAPFC_C_GREEN,           // 绿地
    MAPFC_C_WATER,           // 水面
    MAPFC_C_ROOF,            // 楼顶
    MAPFC_C_ROOF_SP,         // 特殊楼的楼顶（高德画成粉色的那种）
    MAPFC_C_SIDE_LIT,        // 楼侧亮面（向光）
    MAPFC_C_SIDE_MID,        // 楼侧中间
    MAPFC_C_SIDE_DARK,       // 楼侧暗面（背光）
    MAPFC_C_BLD_EDGE,        // 楼边过渡（楼和地面之间）
    MAPFC_C_ROUTE,           // 没走的路线
    MAPFC_C_ROUTE_EDGE,      // 路线描边
    MAPFC_C_PASSED,          // 走过的路线
    MAPFC_NCLS
};

// fmt 2 的 16 色调色板（A2，0xRRGGBB）：每个类别的颜色从表盘样式来，换表盘、换配色马上生效，不等手机。
// 颜色就是手机以前换色表的目标色（FullColor.keys / Buildings.paint）：街区 col[0]、道路 col[1]（三级同色）、绿地 col[2]、
// 水面 col[3]、路线三种照样式；楼顶 roof、背光楼侧 side（0 = 没有楼块，按街区色），向光面、中间那层由街区色往背光色混
// 1/2、3/4，楼边过渡混 3/8，路边过渡是街区和道路各一半
void mapfc_cls_pal(const uint32_t col[4], uint32_t route, uint32_t edge, uint32_t passed, uint32_t roof, uint32_t side,
                   uint32_t out[MAPFC_NCLS]);
// a 往 b 混 t/256（每个通道四舍五入）
uint32_t mapfc_mix(uint32_t a, uint32_t b, uint32_t t);
// fmt 3：混色表（mapfc_t.pal 里存的 a | b << 4 | t << 8）按 16 类的颜色 cls 换成 n 种颜色
void mapfc_mix_pal(const uint32_t cls[MAPFC_NCLS], const uint16_t *mix, int n, uint32_t *out);
// 0xRRGGBB → RGB565，四舍五入（同手机 FullColor 量化：fmt 1 的调色板就是这样来的，fmt 2 照样换，颜色和以前一样）
uint16_t mapfc_to565(uint32_t c);

// 只读头。不认：长度不够、hdr_len < 44、格式不是 1、2、3、宽高 0 或超限、锚点出图、颜色数 0 或超 256（fmt 2 类别数超 16）、每像素毫米 0
bool mapfc_head(const uint8_t *p, size_t n, mapfc_head_t *h);
// 解开后的字节数：fmt 1、3 每像素 1 字节，fmt 2 两个像素 1 字节
static inline size_t mapfc_bytes(const mapfc_head_t *h)
{
    size_t n = (size_t)h->w * h->h;
    return h->fmt == MAPFC_FMT_CLS4_DEFLATE ? (n + 1) / 2 : n;
}
// 解压出 mapfc_bytes 个字节（fmt 1 按行，fmt 2 按分块顺序、原样）。dst 为 NULL 只校验（不占整张图的内存）：
// 解出来的字节数正好对、流正常结束、下标都小于 ncol 才返回 true
bool mapfc_inflate(const mapfc_head_t *h, uint8_t *dst);

// 存着的一帧（ride_state.c 加锁存一份，预览不加锁存一份）
// px 按 16×16 分块存（A3）：表盘按朝向转着取样，车头不朝北时一行屏幕像素在图里是斜着走的，按行存每个像素都可能
// 落在新的缓存行（PSRAM 的数据缓存行 64 字节），分块后一块 256 字节，斜着走也多半还在同几行缓存里。
// 布局正好 w×h 字节（不补边）：先按 16 行一条带，带里按 16 列一块，块里按行；最右一块宽 w%16、最下一条带高 h%16
// （除不尽时），所以块的行宽和带高要按位置算，见 mapfc_tile_off。线协议不变，只是解码后的内存布局
// fmt 2 每像素 4 位：分块顺序里第 k 个像素在第 k/2 字节，k 为偶数的在低 4 位（手机就按这个顺序发，解压直接落地，不用重排）
typedef struct {
    bool have;
    mapfc_head_t h;          // 头（h.pal、h.z 无效）。h.fmt 决定 px 每像素几位
    uint16_t pal[256];       // fmt 1 的 RGB565；fmt 3 的混色表（a | b << 4 | t << 8）；fmt 2 不用（颜色在表盘）
    uint8_t *px;             // fmt 1、3：w×h 个下标；fmt 2：(w×h+1)/2 字节。都按分块存（mapfc_tile_off）
    size_t cap;              // px 的容量（换帧时尺寸没变大就原地解）
    int64_t t_ms;            // 收到的时刻（uk_now_ms 的时钟）
    uint8_t seq;             // 换一帧加 1
} mapfc_t;

// 分块布局里 (u, v) 的下标的位置（0 ≤ u < w，0 ≤ v < h）
#define MAPFC_TILE 16
static inline size_t mapfc_tile_off(int w, int h, int u, int v)
{
    int ub = u & ~(MAPFC_TILE - 1), vb = v & ~(MAPFC_TILE - 1);
    int tw = w - ub < MAPFC_TILE ? w - ub : MAPFC_TILE;   // 这一块的宽（最右一块可能窄）
    int bh = h - vb < MAPFC_TILE ? h - vb : MAPFC_TILE;   // 这条带的高（最下一条可能矮）
    return (size_t)vb * w + (size_t)ub * bh + (size_t)(v & (MAPFC_TILE - 1)) * tw + (u & (MAPFC_TILE - 1));
}

// 分块布局里第 off 个像素的下标（off = mapfc_tile_off）
static inline uint8_t mapfc_idx(const mapfc_t *f, size_t off)
{
    return f->h.fmt == MAPFC_FMT_CLS4_DEFLATE ? (f->px[off >> 1] >> ((off & 1) << 2)) & 15 : f->px[off];
}

// 把校验过的 h 解进 f（分块存）：容量够就原地解，不够用 alloc 换一块更大的。失败返回 false，f->have 清掉。
// fmt 1 解码要 32 KB 环形缓冲重排；fmt 2 手机已经按分块顺序排好，直接解进 f->px
bool mapfc_store(mapfc_t *f, const mapfc_head_t *h, int64_t now_ms, void *(*alloc)(size_t), void (*fr)(void *));
void mapfc_free(mapfc_t *f, void (*fr)(void *));

typedef enum {
    MAPFC_OK = 0,
    MAPFC_NONE,    // 没有帧
    MAPFC_STYLE,   // 帧是照别的样式画的（换了表盘或配色，新帧还没到）
    MAPFC_FRAME,   // 坐标系对不上
    MAPFC_OLD,     // 超过 MAPFC_MAX_AGE_MS 没收到新帧
    MAPFC_AWAY,    // 车已经开出这张图
} mapfc_why_t;
// 现在能不能画全彩帧。(x, y) 是 #p 的平面坐标（米）。tok 是表盘当前的样式号（比 fmt 1 的帧），gtok 是视角号（比 fmt 2 的帧）
mapfc_why_t mapfc_usable(const mapfc_t *f, uint16_t tok, uint16_t gtok, int pos_frame, float x, float y, int64_t now_ms);

// ---- 四色底图放掉、要回来（A4）----
// 全彩帧（fmt 2，说明 App 认 G,MR）连续能用 MAPFC_RELEASE_MS 以后放掉四色底图的像素（1000×1000 约 250 KB），只留头；
// 之后再收到四色底图也只记头、回 K。全彩帧不能用了（回退）就向手机要（G,MR），没到每 MAPFC_ASK_EVERY_MS 再要一次；
// 到之前地图画纯底色加路线和车标。四色底图到了（mapfc_hold_got4）回到平常
#define MAPFC_RELEASE_MS 10000
#define MAPFC_ASK_EVERY_MS 8000
typedef struct {
    int64_t ok_since;        // 全彩帧从什么时候起一直能用；0 = 现在不能用
    bool released;           // 四色底图的像素放掉了
    int64_t asked_ms;        // 上次要四色底图的时刻；0 = 没在要
} mapfc_hold_t;
enum { MAPFC_HOLD_NONE = 0, MAPFC_HOLD_RELEASE, MAPFC_HOLD_ASK };
// 每次表盘判断完能不能画全彩帧调一次。fc_ok：现在画全彩帧；cls：这帧是 fmt 2；have4：手上有四色底图的像素。
// 返回要做的事：放掉四色底图的像素、或者发 G,MR
int mapfc_hold_step(mapfc_hold_t *s, bool fc_ok, bool cls, bool have4, int64_t now_ms);
// 收到一张四色底图：放掉了、或者正在要时，存不存像素（不存就只记头）
static inline bool mapfc_hold_keep4(const mapfc_hold_t *s) { return !s->released || s->asked_ms != 0; }
// 四色底图的像素存好了
static inline void mapfc_hold_got4(mapfc_hold_t *s)
{
    s->released = false;
    s->asked_ms = 0;
}

// 屏幕到图片：车在图片里的位置 (cu, cv)，屏幕上离车 (dx, dy) 像素的点在图片的
//   u = cu + dx·cs − dy·sn，v = cv + dx·sn + dy·cs
// 屏幕和图片一比一（手机按表盘的每像素米数出图）；δ = 现在的朝向 − 帧的朝向。倾斜视角下这是近似（只在两帧之间用）
typedef struct {
    float cu, cv, cs, sn;
} mapfc_xf_t;
// hdg 可以带小数（地图位置平滑后的朝向，motonav.h mn_pose_t）
void mapfc_xform(const mapfc_head_t *h, float x, float y, float hdg, mapfc_xf_t *o);
// 同上，屏幕一像素 = 图片 k 像素（cs、sn 已乘 k）。k = 1 就是 mapfc_xform
void mapfc_xform_k(const mapfc_head_t *h, float x, float y, float hdg, float k, mapfc_xf_t *o);

// ---- 换表盘时的过渡帧（数据层常驻，docs/operation-logic.md「地图订阅」）----
// 换到视角不同的地图表盘（比例尺、地图区不同，视角号对不上）：新视角的帧到之前，先把手上这帧 fmt 2 按比例缩放着画，
// 不退回四色底图（四色底图可能已经放掉了，A4）。颜色照新表盘的调色板（fmt 2 不带颜色）。fmt 1 带着旧表盘的颜色，不这样用。
// 返回 MAPFC_OK = 可以当过渡帧画（视角号不同、坐标系对、不太旧、车在图里），否则同 mapfc_usable 的原因（视角一样时返回 MAPFC_STYLE，
// 那种情况走 mapfc_usable）
mapfc_why_t mapfc_interim(const mapfc_t *f, uint16_t gtok, int pos_frame, float x, float y, int64_t now_ms);
// 过渡帧的缩放：表盘每屏幕像素 m_px 米，帧锚点处横向每像素 mmx 毫米 → 屏幕一像素 = 图片几像素
float mapfc_interim_k(const mapfc_head_t *h, float m_px);

// ---- 新旧两帧（A8）----
// 新帧刚换上时，车往前开、往一边转，屏幕上新帧盖不到的那一小条从上一帧取（以前是四色底图）。fmt 2、3 留上一帧
// （fmt 3 两帧 8 位，530×530 共 562 KB；PSRAM 堆够，见 docs/operation-logic.md 10.10）。上一帧在新帧盖满视野（mapfc_covers）后、或换上新帧 MAPFC_OLD_KEEP_MS 后放掉。
#define MAPFC_OLD_KEEP_MS 5000
// 新帧 fresh 解好了，换上：cur、fresh 都是 fmt 2 或 3、视角号和坐标系一样时 cur 降为 old（old 原来的内存调用方已经拿走当 fresh 的缓冲），
// 否则 cur 的内存放掉、old 清空。fresh 交出去后清零
void mapfc_push(mapfc_t *cur, mapfc_t *old, mapfc_t *fresh, void (*fr)(void *));
// 屏幕上要画的区域（地图区和圆裁的交）是不是整个落在帧里。(car_x, car_y) 车在屏幕上的位置，xf 是这帧现在的换算，
// 地图区 [x1, x2] × [y1, y2]（含），圆心 (ccx, ccy) 半径 r（r ≤ 0 不裁圆）。沿区域边界取一圈点逐个查
bool mapfc_covers(const mapfc_head_t *h, const mapfc_xf_t *xf, float car_x, float car_y, int x1, int y1, int x2, int y2,
                  float ccx, float ccy, float r);

// ---- 地图订阅（G,MS）跟着表盘走（docs/operation-logic.md「地图订阅」）----
// 换表盘时先删旧表盘再建新的。以前旧地图对象删掉时就报 G,MS,0，地图表盘换地图表盘变成「停 → 新样式」，手机先停出图再起。
// 现在：地图对象建好、样式变了就报它的样式；建完一个表盘还没有地图对象才报 G,MS,0；删对象、进菜单都不报。一样的不重复报
typedef struct {
    char told[160];          // 最后报出去的那条，开机是 "G,MS,0"
    int maps;                // 这次建表盘建了几个地图对象
} mapfc_sub_t;
void mapfc_sub_init(mapfc_sub_t *s);
void mapfc_sub_begin(mapfc_sub_t *s);
// 地图对象报样式（line 是 s3ext_fmt_mapstyle 出的整条）。返回要发的那条，一样的不发返回 NULL
const char *mapfc_sub_style(mapfc_sub_t *s, const char *line);
// 只算一个地图对象（建对象时调；样式随后报）
static inline void mapfc_sub_map(mapfc_sub_t *s) { s->maps++; }
// 表盘建完：没有地图对象、上次报的不是 0 就返回 stop（"G,MS,0"），否则 NULL
const char *mapfc_sub_end(mapfc_sub_t *s, const char *stop);
