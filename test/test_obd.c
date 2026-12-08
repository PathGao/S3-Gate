// 主机上跑：cc -I main test/test_obd.c main/obd_sess.c main/obd_conn.c main/elm.c main/fuel.c -lm -o /tmp/t && /tmp/t
// ELM327 会话状态机对着一个假接头跑：正常初始化和轮询、NO DATA、SEARCHING、分包、多个电脑回答、乱码、超时、
// 适配器自己重启、熄火和恢复；连接状态机的扫描窗口、退避、熄火后长等待。
#include <stdio.h>
#include <string.h>
#include "check.h"
#include "elm.h"
#include "fuel.h"
#include "obd_conn.h"
#include "obd_sess.h"

// ---------- 假接头 ----------

typedef struct {
    bool ign;              // 点火
    bool garble;           // 回乱码
    bool no_merge;         // 不认合并请求：010C0D 只答 0C
    bool ecu_not_7e8;      // 锁到 7E8 后不回答
    bool no_atrv;          // 不认 ATRV
    bool iat_nodata;       // 支持表说有 0F，实际回 NO DATA
    bool no_a4;            // 车不支持 A4
    bool no_a6;            // 车不支持 A6 总里程
    bool mute;             // 这一条不回答（模拟超时）
    bool locked;
    float volt;
    char stale[32];        // 下一条先插一个迟到的旧回包
} car_t;
static car_t car;

static uint32_t bm_of(int base, const int *pids, int n)
{
    uint32_t w = 0;
    for (int i = 0; i < n; i++)
        if (pids[i] > base && pids[i] <= base + 0x20) w |= 1u << (31 - (pids[i] - base - 1));
    return w;
}

static const int SUP[] = {0x04, 0x10, 0x05, 0x0C, 0x0D, 0x0F, 0x11, 0x20, 0x2F, 0x40, 0x42, 0x46, 0x51, 0x60, 0x80, 0xA0, 0xA4, 0xA6};
#define NSUP (int)(sizeof SUP / sizeof SUP[0])

static void reply(const char *cmd, char *out)
{
    out[0] = 0;
    if (car.mute) {
        car.mute = false;
        return;
    }
    if (car.stale[0]) {
        strcpy(out, car.stale);
        car.stale[0] = 0;
    }
    char *o = out + strlen(out);
    if (car.garble) {
        strcpy(o, "\x13\x9a#$\r410C1\r>");
        return;
    }
    if (!strcmp(cmd, "ATWS")) { strcpy(o, "\r\rELM327 v2.3\r\r>"); return; }
    if (!strcmp(cmd, "ATI")) { strcpy(o, "ELM327 v2.3\r\r>"); return; }
    if (!strcmp(cmd, "ATRV")) {
        if (car.no_atrv) strcpy(o, "?\r\r>");
        else snprintf(o, 32, "%.1fV\r\r>", car.volt);
        return;
    }
    if (!strcmp(cmd, "ATDPN")) { strcpy(o, "A6\r\r>"); return; }
    if (!strncmp(cmd, "ATCRA", 5)) { car.locked = cmd[5] != 0; strcpy(o, "OK\r\r>"); return; }
    if (!strcmp(cmd, "ATAR")) { car.locked = false; strcpy(o, "OK\r\r>"); return; }
    if (!strncmp(cmd, "AT", 2)) { strcpy(o, "OK\r\r>"); return; }
    if (strncmp(cmd, "01", 2)) { strcpy(o, "?\r\r>"); return; }
    if (!car.ign || (car.locked && car.ecu_not_7e8)) { strcpy(o, "NO DATA\r\r>"); return; }
    int pid;
    sscanf(cmd + 2, "%2x", &pid);
    if (pid % 0x20 == 0) {
        int sup[NSUP];
        int n = 0;
        for (int i = 0; i < NSUP; i++)
            if (!(car.no_a4 && SUP[i] == 0xA4) && !(car.no_a6 && SUP[i] == 0xA6)) sup[n++] = SUP[i];
        if (pid == 0 && !car.locked) {   // 两个电脑回答，第二个（变速箱）只支持少数几项
            snprintf(o, 128, "SEARCHING...\r4100%08X\r4100%08X\r\r>", bm_of(0, sup, n), 0x80000000u);
        } else {
            snprintf(o, 64, "41%02X%08X\r\r>", pid, bm_of(pid, sup, n));
        }
        return;
    }
    switch (pid) {
    case 0x0C:
        if (cmd[4] == '0' && cmd[5] == 'D' && !car.no_merge) strcpy(o, "410C1AF80D32\r\r>");
        else strcpy(o, "410C1AF8\r\r>");
        return;
    case 0x0D: strcpy(o, "410D32\r\r>"); return;
    case 0x04: strcpy(o, "41044D\r\r>"); return;     // 77/255 → 30 %
    case 0x10: strcpy(o, "41100190\r\r>"); return;   // 400/100 → 4.00 g/s
    case 0x05: strcpy(o, "41057B\r\r>"); return;
    case 0x0F: strcpy(o, car.iat_nodata ? "NO DATA\r\r>" : "410F46\r\r>"); return;
    case 0x11: strcpy(o, "41111A\r\r>"); return;
    case 0x2F: strcpy(o, "412F80\r\r>"); return;
    case 0x42: strcpy(o, "41423200\r\r>"); return;
    case 0x46: strcpy(o, "41463C\r\r>"); return;
    case 0x51: strcpy(o, "415101\r\r>"); return;
    case 0xA4: strcpy(o, "41A402300BB8\r\r>"); return;
    case 0xA6: strcpy(o, "41A60001E240\r\r>"); return;   // 123456 × 0.1 km
    default: strcpy(o, "NO DATA\r\r>"); return;
    }
}

// ---------- 跑会话 ----------

static obd_sess_t S;
static elm_rx_t R;
static int64_t now;
static char last[32];
static bool pending;
static char sent[4096][16];
static int nsent;

static void cap(const char *c, void *ctx)
{
    (void)ctx;
    snprintf(last, sizeof last, "%s", c);
    if (nsent < 4096) snprintf(sent[nsent], 16, "%s", c);
    nsent++;
    pending = true;
}

static void on_frame(const char *t, void *ctx)
{
    (void)ctx;
    obd_sess_frame(&S, t, now);
}

// 每 25 ms 一拍；接头在下一拍回答，回包分两半到（测分帧）
static void run(int ms)
{
    for (int t = 0; t < ms; t += 25) {
        now += 25;
        if (pending) {
            pending = false;
            char out[512];
            reply(last, out);
            size_t n = strlen(out), h = n / 2;
            elm_rx_feed(&R, (const uint8_t *)out, h, on_frame, NULL);
            elm_rx_feed(&R, (const uint8_t *)out + h, n - h, on_frame, NULL);
        }
        obd_sess_tick(&S, now);
        if (S.flush_rx) {
            S.flush_rx = false;
            elm_rx_reset(&R);
        }
    }
}

static int count(const char *cmd, int from)
{
    int c = 0;
    for (int i = from; i < nsent && i < 4096; i++) c += !strcmp(sent[i], cmd);
    return c;
}

static void start(void)
{
    memset(&S, 0, sizeof S);
    S.send = cap;
    elm_rx_reset(&R);
    pending = false;
    nsent = 0;
    now = 1000000;
    obd_sess_start(&S, now);
}

static void car_default(void)
{
    memset(&car, 0, sizeof car);
    car.ign = true;
    car.volt = 14.1f;
}

static obd_vals_t vals(void)
{
    obd_vals_t v;
    obd_sess_vals(&S, now, &v);
    return v;
}

static void test_init_and_poll(void)
{
    car_default();
    start();
    run(3000);
    static const char *const want[] = {"ATWS", "ATE0", "ATL0", "ATS0", "ATH0", "ATAT1", "ATI", "ATRV",
                                       "ATSP0", "0100", "ATDPN", "ATSH7E0", "ATCRA7E8", "0100",
                                       "0120", "0140", "0160", "0180", "01A0"};
    for (int i = 0; i < (int)(sizeof want / sizeof want[0]); i++) CHECK(!strcmp(sent[i], want[i]));
    CHECK_EQ(S.phase, OBD_PH_LIVE);
    CHECK(S.adapter_ok);
    CHECK_EQ(S.proto, 6);
    CHECK(S.locked);
    obd_vals_t v = vals();
    CHECK(v.has_rpm);
    CHECK_EQ(v.rpm, 1726);
    CHECK(v.has_kmh);
    CHECK_EQ(v.kmh, 50);
    CHECK(v.has_cool);
    CHECK_EQ(v.cool_c, 83);
    CHECK(v.has_iat);
    CHECK_EQ(v.iat_c, 30);
    CHECK(v.has_fuel);
    CHECK_EQ(v.fuel_pct, 50);
    CHECK(v.has_thr);
    CHECK_EQ(v.thr_pct, 10);
    CHECK(v.has_amb);
    CHECK_EQ(v.amb_c, 20);
    CHECK(v.has_volt);
    CHECK_NEAR(v.volt, 14.1, 1e-4);   // ATRV，不是 0142 的 12.8
    CHECK_EQ(v.fuel_type, 1);
    CHECK_EQ(v.rpm_pid, 1);
    CHECK_EQ(v.gear, '3');
    CHECK(v.has_odo);
    CHECK_NEAR(v.odo_km, 12345.6, 0.01);
    CHECK(v.has_load);
    CHECK_EQ(v.load_pct, 30);
    CHECK(v.has_maf);
    CHECK_NEAR(v.maf_gps, 4.0, 1e-4);
    // 锁定后支持表只剩发动机电脑的：第二个电脑的 0x01 位没了
    CHECK(!elm_pid_supported(S.bm, 0x01));

    // 频率：5 秒里转速车速约 10 Hz，水温每 2 秒，燃料类型只读一次
    int from = nsent;
    run(5000);
    int fast = count("010C0D1", from);
    CHECK(fast >= 35 && fast <= 55);
    int cool = count("01051", from);
    CHECK(cool >= 2 && cool <= 3);
    CHECK_EQ(count("01511", 0), 1);
    CHECK_EQ(count("0142", from) + count("01421", from), 0);
    int amb = count("01461", from);
    CHECK(amb <= 1);
    int load = count("01041", from);   // 负荷 200 ms 一次
    CHECK(load >= 18 && load <= 27);
    int maf = count("01101", from);    // 进气流量每秒
    CHECK(maf >= 4 && maf <= 6);
    CHECK_EQ(count("01A61", 0), 1);   // 总里程每 60 秒一次：开头读一次，5 秒里不再读
    // 60 秒后再读一次；中间一直算有值（过期按 3 个周期）
    from = nsent;
    run(60000);
    CHECK_EQ(count("01A61", from), 1);
    CHECK(vals().has_odo);
}

static void test_saved_proto(void)
{
    car_default();
    memset(&S, 0, sizeof S);
    S.send = cap;
    S.saved_proto = 6;
    elm_rx_reset(&R);
    pending = false;
    nsent = 0;
    now = 0;
    obd_sess_start(&S, now);
    run(2000);
    CHECK_EQ(count("ATSPA6", 0), 1);
    CHECK_EQ(count("ATSP0", 0), 0);
    CHECK_EQ(S.phase, OBD_PH_LIVE);
}

static void test_nodata_pid(void)
{
    car_default();
    car.iat_nodata = true;
    start();
    run(15000);
    CHECK_EQ(S.phase, OBD_PH_LIVE);
    CHECK(!S.t[OT_IAT].on);   // 别的 PID 都答，只有它 NO DATA 三次：不再问
    int from = nsent;
    run(5000);
    CHECK_EQ(count("010F1", from), 0);
    CHECK(!vals().has_iat);
    CHECK(vals().has_rpm);
}

static void test_ignition(void)
{
    car_default();
    start();
    run(3000);
    CHECK_EQ(S.phase, OBD_PH_LIVE);
    // 熄火：车上电脑都不答，几秒内进 NOECU；没有任务因为熄火被当成「不支持」关掉
    car.ign = false;
    car.volt = 12.4f;
    run(5000);
    CHECK_EQ(S.phase, OBD_PH_NOECU);
    for (int k = 0; k < OT_N; k++)
        if (k != OT_FTYPE && k != OT_SPD) CHECK(S.t[k].on);
    obd_vals_t v = vals();
    CHECK(!v.has_rpm);
    CHECK(!v.has_kmh);
    CHECK(v.has_volt);   // ATRV 照样有
    CHECK(!S.want_drop);
    // 再点火：探测拿到 0100，回到轮询
    car.ign = true;
    run(OBD_PROBE_MS + 2000);
    CHECK_EQ(S.phase, OBD_PH_LIVE);
    CHECK(vals().has_rpm);

    // 熄火够久、电压低：请求断开
    car.ign = false;
    run(5000);
    CHECK_EQ(S.phase, OBD_PH_NOECU);
    run(OBD_DROP_AFTER_MS);
    CHECK(S.want_drop);
}

static void test_ignition_off_at_start(void)
{
    car_default();
    car.ign = false;
    car.volt = 12.3f;
    memset(&S, 0, sizeof S);
    S.send = cap;
    S.drop_after_ms = 15000;   // 熄火断开后再连上：短
    elm_rx_reset(&R);
    pending = false;
    nsent = 0;
    now = 0;
    obd_sess_start(&S, now);
    run(3000);
    CHECK_EQ(S.phase, OBD_PH_NOECU);   // 0100 回 NO DATA
    CHECK(!S.tables_done);
    run(11000);
    CHECK(!S.want_drop);
    run(3000);
    CHECK(S.want_drop);
    // 车上电：补完初始化（ATDPN、支持表、锁定）再轮询
    S.want_drop = false;
    S.noecu_ms = now;
    car.ign = true;
    int from = nsent;
    run(OBD_PROBE_MS + 3000);
    CHECK_EQ(S.phase, OBD_PH_LIVE);
    CHECK_EQ(count("ATDPN", from), 1);
    CHECK_EQ(count("0120", from), 1);
}

static void test_timeout_and_stale(void)
{
    car_default();
    start();
    run(3000);
    // 这一条不回答：1.2 秒后清缓冲、原样重发
    car.mute = true;   // 在路上的这一条（最后发出的）接头不回答
    char cmd[16];
    strcpy(cmd, last);
    int from = nsent;
    run(OBD_TMO_POLL_MS + 100);
    CHECK(nsent - from >= 1);
    CHECK(!strcmp(sent[from], cmd));   // 超时后第一条就是原样重发
    CHECK_EQ(S.phase, OBD_PH_LIVE);
    // 迟到的旧回包插在下一条前面：丢掉，值不被它改
    strcpy(car.stale, "41057B\r\r>");   // 水温，但下一条问的多半是转速
    run(500);
    CHECK_EQ(S.phase, OBD_PH_LIVE);
    CHECK_EQ(vals().rpm, 1726);
    CHECK_EQ(vals().cool_c, 83);
}

static void test_garble_and_banner(void)
{
    car_default();
    start();
    run(3000);
    int from = nsent;
    car.garble = true;
    run(300);
    car.garble = false;
    CHECK(count("ATWS", from) >= 1);   // 连续乱码：从头初始化
    run(3000);
    CHECK_EQ(S.phase, OBD_PH_LIVE);
    // 没人问却来了版本号：适配器重启过
    from = nsent;
    pending = false;
    S.inflight = false;
    const char *b = "\r\rELM327 v2.3\r\r>";
    elm_rx_feed(&R, (const uint8_t *)b, strlen(b), on_frame, NULL);
    CHECK_EQ(S.phase, OBD_PH_INIT);
    CHECK_EQ(count("ATWS", from), 1);
    run(3000);
    CHECK_EQ(S.phase, OBD_PH_LIVE);
}

static void test_unlock(void)
{
    car_default();
    car.ecu_not_7e8 = true;
    start();
    run(3000);
    CHECK_EQ(count("ATAR", 0), 1);
    CHECK_EQ(count("ATSH7DF", 0), 1);
    CHECK_EQ(S.phase, OBD_PH_LIVE);
    CHECK(!S.locked);
    CHECK(elm_pid_supported(S.bm, 0x01));   // 没锁：0100 是两个电脑按位或
    CHECK(count("010C0D", 0) > 5);   // 没锁：不带回包个数
    CHECK(vals().has_rpm);
}

static void test_split(void)
{
    car_default();
    car.no_merge = true;
    start();
    run(4000);
    CHECK(S.split);
    int from = nsent;
    run(2000);
    CHECK(count("010C1", from) > 5);
    CHECK(count("010D1", from) > 5);
    CHECK(vals().has_kmh);
    CHECK_EQ(vals().kmh, 50);
}

static void test_no_a4_no_atrv(void)
{
    car_default();
    car.no_a4 = true;
    car.no_a6 = true;
    car.no_atrv = true;
    start();
    run(5000);
    CHECK_EQ(S.phase, OBD_PH_LIVE);
    CHECK_EQ(vals().gear, 0);   // 不支持 A4：档位保持「不知道」
    CHECK_EQ(count("01A41", 0), 0);
    CHECK(!vals().has_odo);           // 不支持 A6：里程格显示「-」
    CHECK_EQ(count("01A61", 0), 0);
    CHECK(!S.atrv_ok);
    CHECK(count("01421", 0) >= 1);   // 电压改问 0142
    CHECK_NEAR(vals().volt, 12.8, 1e-4);
}

static void test_conn(void)
{
    obd_conn_t c;
    oc_init(&c);
    int64_t t = 0;
    oc_tick(&c, t);
    CHECK_EQ(c.st, OC_OFF);
    CHECK(!oc_want_scan(&c));
    oc_mode(&c, true, t);
    CHECK(oc_want_scan(&c));
    // 扫 20 秒没找到：找不到，退避 2 秒再扫
    t += OC_SCAN_WINDOW_MS;
    oc_tick(&c, t);
    CHECK_EQ(c.st, OC_WAIT);
    CHECK(c.not_found);
    CHECK_EQ(c.until - t, 2000);
    t += 2000;
    oc_tick(&c, t);
    CHECK_EQ(c.st, OC_SCAN);
    // 找到 → 连接 → 好了
    oc_found(&c, t);
    CHECK_EQ(c.st, OC_CONNECTING);
    CHECK(!oc_want_scan(&c));
    oc_ready(&c, t);
    CHECK_EQ(c.st, OC_UP);
    CHECK(!c.not_found);
    // 断开：退避按失败次数翻倍，最多 60 秒
    oc_fail(&c, t);
    CHECK_EQ(c.st, OC_WAIT);
    CHECK_EQ(c.until - t, 4000);   // 第 2 次失败（第 1 次是扫描没找到）
    CHECK_EQ(oc_backoff_ms(1), 2000);
    CHECK_EQ(oc_backoff_ms(3), 8000);
    CHECK_EQ(oc_backoff_ms(6), 60000);
    CHECK_EQ(oc_backoff_ms(200), 60000);
    // 车回答了：清零
    t = c.until;
    oc_tick(&c, t);
    oc_found(&c, t);
    oc_ready(&c, t);
    oc_live(&c);
    CHECK_EQ(c.fails, 0);
    // 熄火主动断开：等 10 分钟，随后的断开事件不改等待
    oc_idle_drop(&c, t);
    CHECK(c.idle_drop);
    oc_fail(&c, t + 100);
    CHECK_EQ(c.until, t + OC_IDLE_WAIT_MS);
    oc_tick(&c, t + OC_IDLE_WAIT_MS - 1);
    CHECK_EQ(c.st, OC_WAIT);
    // 用户点搜索：马上扫
    oc_search(&c, t + 1000);
    CHECK_EQ(c.st, OC_SCAN);
    CHECK(!c.idle_drop);
    // 离开汽车模式：全部清掉
    oc_mode(&c, false, t + 2000);
    CHECK_EQ(c.st, OC_OFF);
    oc_search(&c, t + 3000);
    CHECK_EQ(c.st, OC_OFF);
}

// ---------- 油耗、续航（fuel.c）----------

// 匀速开 km 公里：每秒一拍，MAF 固定
static void drive(fuel_t *f, float km, float kmh, float maf, int pct)
{
    int secs = (int)(km / kmh * 3600 + 0.5f);
    for (int i = 0; i < secs; i++) fuel_tick(f, 1, true, pct, true, maf, true, kmh, false);
}

static void test_fuel(void)
{
    fuel_t f;
    fuel_reset(&f);
    // 没填油箱：没有续航
    fuel_tick(&f, 1, true, 50, false, 0, true, 60, false);
    CHECK_EQ(fuel_range_km(&f, 0, 0, false), -1);
    // 读不到油量：没有续航
    fuel_t g;
    fuel_reset(&g);
    fuel_tick(&g, 1, false, 0, false, 0, true, 60, false);
    CHECK_EQ(fuel_range_km(&g, 50, 0, false), -1);
    // 电车：没有续航
    CHECK_EQ(fuel_range_km(&f, 50, 0, true), -1);
    // 没有 MAF、没设默认油耗：按 8 L/100km。50% × 50 L ÷ 8 × 100 = 312.5
    CHECK_NEAR(fuel_avg_l100(&f, 0), 8.0, 1e-4);
    CHECK_EQ(fuel_range_km(&f, 50, 0, false), 313);
    // App 设了默认 6.0
    CHECK_EQ(fuel_range_km(&f, 50, 60, false), 417);

    // 有 MAF：60 km/h、MAF 10 g/s → 10/14.7/740 L/s × 60 s/min… = 5.518 L/100km
    double want = 10.0 / 14.7 / 740.0 * 3600.0 / 60.0 * 100.0;
    drive(&f, 1, 60, 10, 50);
    CHECK_NEAR(fuel_avg_l100(&f, 60), 6.0, 1e-4);   // 不到 2 km：还用默认
    drive(&f, 2, 60, 10, 50);
    CHECK_NEAR(fuel_avg_l100(&f, 60), want, 0.05);
    // 窗口 50 km：开 100 km 高油耗后，旧的低油耗基本淡出
    drive(&f, 100, 60, 20, 50);
    CHECK_NEAR(fuel_avg_l100(&f, 0), want * 2, 0.4);
    CHECK_NEAR(f.sum_km, FUEL_WIN_KM, 0.01);
    // 存盘：每实测 1 km 要一次
    CHECK(fuel_want_save(&f));
    fuel_saved(&f);
    CHECK(!fuel_want_save(&f));
    drive(&f, 1.1f, 60, 20, 50);
    CHECK(fuel_want_save(&f));
    // 怠速（车速 0）只算油不算里程：平均油耗变高
    float before = fuel_avg_l100(&f, 0);
    for (int i = 0; i < 600; i++) fuel_tick(&f, 1, true, 50, true, 8, true, 0, false);
    CHECK(fuel_avg_l100(&f, 0) > before);

    // 油量平滑：浮子晃 ±3% 时续航不跟着跳
    fuel_t h;
    fuel_reset(&h);
    fuel_tick(&h, 1, true, 40, false, 0, false, 0, false);
    for (int i = 0; i < 20; i++) fuel_tick(&h, 1, true, i % 2 ? 43 : 37, false, 0, false, 0, false);
    CHECK_NEAR(h.pct, 40, 1.5);
    // 加满油：油量从 40 跳到 95，续航马上跟着跳
    int r0 = fuel_range_km(&h, 50, 0, false);
    fuel_tick(&h, 1, true, 95, false, 0, false, 0, false);
    CHECK_NEAR(h.pct, 95, 1e-4);
    int r1 = fuel_range_km(&h, 50, 0, false);
    CHECK(r1 > r0 * 2);
    CHECK_EQ(r1, 594);   // 95% × 50 L ÷ 8 × 100
    // 熄火加油（OBD 断开，油量没了）再连上：第一次读到就是新值
    fuel_tick(&h, 1, false, 0, false, 0, false, 0, false);
    CHECK_EQ(fuel_range_km(&h, 50, 0, false), -1);
    fuel_tick(&h, 1, true, 20, false, 0, false, 0, false);
    CHECK_EQ(fuel_range_km(&h, 50, 0, false), 125);
    // 柴油：空燃比、密度不同，同样 MAF 油耗更低
    fuel_t d1, d2;
    fuel_reset(&d1);
    fuel_reset(&d2);
    for (int i = 0; i < 600; i++) {
        fuel_tick(&d1, 1, true, 50, true, 10, true, 60, false);
        fuel_tick(&d2, 1, true, 50, true, 10, true, 60, true);
    }
    CHECK(fuel_avg_l100(&d2, 0) < fuel_avg_l100(&d1, 0));
    // 断了一阵（dt > 5 s）：这段不算
    fuel_t e;
    fuel_reset(&e);
    fuel_tick(&e, 30, true, 50, true, 10, true, 60, false);
    CHECK_NEAR(e.sum_km, 0, 1e-6);
}

int main(void)
{
    RUN(test_init_and_poll);
    RUN(test_saved_proto);
    RUN(test_nodata_pid);
    RUN(test_ignition);
    RUN(test_ignition_off_at_start);
    RUN(test_timeout_and_stale);
    RUN(test_garble_and_banner);
    RUN(test_unlock);
    RUN(test_split);
    RUN(test_no_a4_no_atrv);
    RUN(test_conn);
    RUN(test_fuel);
    return DONE();
}
