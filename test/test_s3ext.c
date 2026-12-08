// 主机上跑：cc -I main test/test_s3ext.c main/s3ext.c main/climb_view.c main/motonav.c -lm -o /tmp/t && /tmp/t
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "s3ext.h"
#include "climb_view.h"
#include "motonav.h"
#include "phone_apply.h"

static s3_msg_t parse(const char *s)
{
    s3_msg_t m;
    s3ext_parse((const uint8_t *)s, strlen(s), &m);
    return m;
}

static bool is_ext(const char *s) { return s3ext_is_ext((const uint8_t *)s, strlen(s)); }

static bool near(double a, double b, double tol) { return fabs(a - b) <= tol; }

// ---- 原版 MotoNav 命令不受影响：ble.c 只把 is_ext 为真的消息分走，原命令一条也不能被认成扩展 ----
static void test_legacy_untouched(void)
{
    static const char *legacy[] = {
        "C", "P", "L,120", "R,35,40", "SL,300", "SR,300", "U,50", "S,1000", "A,0",
        "#v,32", "#p,1,123,-456,90,30", "#k,60,300", "#k", "#j,0f13ff", "#j", "#e,7060,1925,3", "#e",
        "#g,150", "#g", "#y,1", "#y,0", "#h,5", "#h", "#x,1", "#u,100,300,3", "#u", "#c,1,10,20,60,3", "#c",
        "#O1200/15/42", "#M1", "#M0", "#W,1,20,20:46,H,0", "#WX,42,0,0,0,0", "#WXRESET", "#Z,1,1,7",
        "#ZACK,2", "#i,1,10086", "#i,0", "#TM,1765000000,480", "#n,1", "#t,1", "  #v,20  ",
    };
    for (size_t i = 0; i < sizeof legacy / sizeof legacy[0]; i++) {
        if (is_ext(legacy[i])) printf("legacy taken as ext: %s\n", legacy[i]);
        assert(!is_ext(legacy[i]));
    }
    // 原命令照旧解析（抽几条，确认 motonav_parse_text 没被改）
    mn_msg_t m;
    motonav_parse_text((const uint8_t *)"#c,1,10,20,60,3", 15, &m);
    assert(m.kind == MN_CAMS && m.cams.n == 1);
    motonav_parse_text((const uint8_t *)"C", 1, &m);
    assert(m.kind == MN_CLEAR);
    // 扩展命令交给旧解析器也只会被忽略（MotoNav 固件遇到扩展 App 时的行为）
    static const char *ext[] = {"#SH,1,0.1.0", "#SM,1", "#SK?", "#CG,52,2", "#CC", "#CS,2,7,1,-1,0,0,350,-1,-1,-1,-1"};
    for (size_t i = 0; i < sizeof ext / sizeof ext[0]; i++) {
        assert(is_ext(ext[i]));
        motonav_parse_text((const uint8_t *)ext[i], strlen(ext[i]), &m);
        assert(m.kind == MN_IGNORE);
    }
    assert(is_ext("  #SH,1,0.1.0\r\n"));
    assert(!is_ext("#s,1") && !is_ext("#") && !is_ext(""));
}

static void test_parse_s(void)
{
    s3_msg_t m = parse("#SH,1,0.1.0");
    assert(m.kind == S3_HELLO && m.proto == 1 && strcmp(m.app_ver, "0.1.0") == 0);
    assert(parse("#SH,0,0.1.0").kind == S3_NONE);
    assert(parse("#SH,1").kind == S3_NONE);

    m = parse("#SM,2");
    assert(m.kind == S3_MODE && m.mode == 2);
    assert(parse("#SM,3").kind == S3_NONE && parse("#SM").kind == S3_NONE && parse("#SM,1,2").kind == S3_NONE);
    m = parse("#SD,1,5");
    assert(m.kind == S3_DIAL && m.mode == 1 && m.dial == 5);
    assert(parse("#SD,1").kind == S3_NONE && parse("#SD,1,-1").kind == S3_NONE);

    assert(parse("#SK?").kind == S3_SET_QUERY);
    m = parse("#SK,dt,34/50:28/25/23/21/19/17/15/14/13/12/11");
    assert(m.kind == S3_SET && strcmp(m.key, "dt") == 0 && strcmp(m.val, "34/50:28/25/23/21/19/17/15/14/13/12/11") == 0);
    m = parse("#SK,ftp,250");
    assert(m.kind == S3_SET && strcmp(m.key, "ftp") == 0 && strcmp(m.val, "250") == 0);
    assert(parse("#SK,ftp").kind == S3_NONE && parse("#SK,,5").kind == S3_NONE && parse("#SK,toolongkey,5").kind == S3_NONE);

    m = parse("#SG,12345,14,9,5,320");
    assert(m.kind == S3_GPS && m.gps[0] == 12345 && m.gps[1] == 14 && m.gps[2] == 9 && m.gps[3] == 5 && m.gps[4] == 320);
    assert(parse("#SG,-1,-1,-1,-1,-1").kind == S3_GPS);
    assert(parse("#SG,1,2,3,4").kind == S3_NONE);
    m = parse("#SR,1");
    assert(m.kind == S3_RESET && m.item == 1);
    m = parse("#SU,13");
    assert(m.kind == S3_SUB && m.mask == 13);
    assert(parse("#SU,-1").kind == S3_NONE);
    // 不认识的 #S? 静默忽略
    assert(parse("#SX,1").kind == S3_NONE && parse("#SW").kind == S3_NONE);
}

static void test_parse_c(void)
{
    s3_msg_t m = parse("#CG,-35,2");
    assert(m.kind == S3_GRADE && m.grade_x10 == -35 && m.grade_q == 2);
    assert(parse("#CG,35,3").kind == S3_NONE && parse("#CG,35").kind == S3_NONE);

    m = parse("#CS,2,7,1,-1,1200,64,350,850,52,61,-1");
    assert(m.kind == S3_CLIMB);
    int want[11] = {2, 7, 1, -1, 1200, 64, 350, 850, 52, 61, -1};
    assert(memcmp(m.cs, want, sizeof want) == 0);
    assert(parse("#CS,4,7,1,-1,1200,64,350,850,52,61,-1").kind == S3_NONE);  // 状态只有 0..3
    assert(parse("#CS,2,7,1,-1,1200,64,350,850,52,61").kind == S3_NONE);     // 少一个字段

    m = parse("#CP,7,4,0,100,1234,5,-3,10");
    assert(m.kind == S3_PROFILE && m.pid == 7 && m.n == 4 && m.start_m == 0 && m.step_m == 100);
    assert(m.dm[0] == 1234 && m.dm[1] == 1239 && m.dm[2] == 1236 && m.dm[3] == 1246);
    assert(parse("#CP,7,4,0,100,1234,5,-3").kind == S3_NONE);       // 差分少一个
    assert(parse("#CP,7,4,0,100,1234,5,-3,10,1").kind == S3_NONE);  // 多一个
    assert(parse("#CP,7,49,0,100,1").kind == S3_NONE);              // 最多 48 点
    assert(parse("#CP,7,2,0,0,1,1").kind == S3_NONE);               // 间距 0
    // 48 点、约 250 字节的整条也收
    char buf[400];
    int n = snprintf(buf, sizeof buf, "#CP,9,48,0,25,1000");
    for (int i = 1; i < 48; i++) n += snprintf(buf + n, sizeof buf - n, ",%d", i % 2 ? 12 : -3);
    m = parse(buf);
    assert(m.kind == S3_PROFILE && m.n == 48 && m.dm[47] == 1000 + 24 * 12 - 23 * 3);

    assert(parse("#CC").kind == S3_CLIMB_CLEAR);
    assert(parse("#CC,1").kind == S3_NONE);
}

// ---- 没握手不回传 ----
static void test_link_gate(void)
{
    s3_link_t l;
    s3ext_link_reset(&l);
    assert(!s3ext_link_may_send(&l, "G,H,1,x"));
    assert(!s3ext_link_may_send(&l, "D,120"));
    assert(s3ext_link_may_send(&l, "U,1") && s3ext_link_may_send(&l, "K,3,1") && s3ext_link_may_send(&l, "T,A"));

    ride_state_t s = {0};
    s.csc_connected = true;
    s.wheel_m = 1234;
    char out[S3_TICK_MAX][S3_MSG_LEN];
    s3_msg_t su = parse("#SU,15");
    s3ext_link_feed(&l, &su);   // 没 #SH 的订阅不算
    assert(l.sub == 0);
    assert(s3ext_tick_msgs(&l, &s, true, 1000, out) == 0);

    s3_msg_t h = parse("#SH,1,0.1.0");
    s3ext_link_feed(&l, &h);
    assert(l.ext && s3ext_link_may_send(&l, "G,M,1"));
    // 只有轮速 D,
    assert(s3ext_tick_msgs(&l, &s, true, 1000, out) == 1 && strcmp(out[0], "D,1234") == 0);
    assert(s3ext_tick_msgs(&l, &s, false, 1000, out) == 0);   // 不在自行车模式不发 D,
    s3ext_link_feed(&l, &su);
    assert(l.sub == 15);
    assert(s3ext_tick_msgs(&l, &s, true, 1000, out) == 3);
    assert(strncmp(out[0], "G,LR,", 5) == 0 && strncmp(out[1], "G,LM,", 5) == 0 && strcmp(out[2], "D,1234") == 0);
    s3_msg_t su0 = parse("#SU,0");
    s3ext_link_feed(&l, &su0);
    assert(s3ext_tick_msgs(&l, &s, true, 1000, out) == 1);

    s3ext_link_reset(&l);   // 断开
    assert(!l.ext && l.sub == 0 && !s3ext_link_may_send(&l, "G,M,1"));
    assert(s3ext_tick_msgs(&l, &s, true, 1000, out) == 0);
}

static void test_fmt(void)
{
    char b[128];
    s3_hello_t h = {.fw = "0.3.1", .mode = 1, .dial = {2, 5, 0}, .count = {14, 8, 75}};
    assert(s3ext_fmt_hello(b, sizeof b, &h) > 0);
    assert(strcmp(b, "G,H,1,0.3.1,1,2,5,0,1fc0ef,14/8/75") == 0);   // caps：设置、配色、传感器绑定、订阅、通知、模型、爬坡、全彩地图、4 位类别、音乐频谱、缺片回报、表盘列表、原路线、8 位混色

    ride_state_t s = {0};
    s.speed_src = SPD_CSC;
    s.speed_kmh = 28.44f;
    s.trip_km = 12.3456f;
    s.ride_s = 3723;
    s.max_kmh = 42.3f;
    s.csc_connected = true;
    s.cadence_rpm = 86.4f;
    s3ext_fmt_lr(b, sizeof b, &s, 5000);
    assert(strcmp(b, "G,LR,5000,284,2,12346,3723,423,86,-1,-1,-1") == 0);
    s.speed_src = SPD_NONE;
    s.csc_connected = false;
    s.has_hr = true;
    s.hr_bpm = 150;
    s3ext_fmt_lr(b, sizeof b, &s, 1);
    assert(strcmp(b, "G,LR,1,-1,0,12346,3723,423,-1,150,-1,-1") == 0);
    s.has_power = true;   // 功率计：3 秒功率和左腿 %
    s.power_w = 245;
    s3ext_fmt_lr(b, sizeof b, &s, 2);
    assert(strcmp(b, "G,LR,2,-1,0,12346,3723,423,-1,150,245,-1") == 0);   // 没有平衡
    s.power_bal = 48;
    s3ext_fmt_lr(b, sizeof b, &s, 2);
    assert(strcmp(b, "G,LR,2,-1,0,12346,3723,423,-1,150,245,48") == 0);
    s.has_power = false;
    s.power_bal = 0;

    s.model_on = true;
    s.wbal_j = NAN;
    s.zone = 3;
    s.tgt_lo_w = 190;
    s.tgt_hi_w = 210;
    s.shift_dir = 2;
    s.gear_f = 50;
    s.gear_r = 17;
    s.tgt_cad = 88;
    s.pwr_est = true;
    s.power_est_w = 201.4f;
    s3ext_fmt_lm(b, sizeof b, &s, 7);
    assert(strcmp(b, "G,LM,7,-1,3,190,210,2,50,17,88,201") == 0);
    s.model_on = false;
    s3ext_fmt_lm(b, sizeof b, &s, 7);
    assert(strcmp(b, "G,LM,7,-1,-1,-1,-1,0,-1,-1,-1,-1") == 0);

    s.has_g = true;
    s.g_lat = -0.234f;
    s.g_lon = 0.5f;
    s3ext_fmt_lg(b, sizeof b, &s, 9);
    assert(strcmp(b, "G,LG,9,-1,-23,50") == 0);
    s.has_lean = true;   // 倾角 x10，左倾为负
    s.lean_deg = -31.26f;
    s3ext_fmt_lg(b, sizeof b, &s, 9);
    assert(strcmp(b, "G,LG,9,-313,-23,50") == 0);
    s.has_lean = false;
    assert(s3ext_fmt_hello(b, 10, &h) < 0);   // 放不下不发
}

// 准备一段坡：剖面 5 点间距 100 m，海拔 100.0 120.0 130.0 160.0 170.0 m
static ride_state_t climb_state(void)
{
    ride_state_t s = {0};
    s.grade_ahead = NAN;
    s3_msg_t p = parse("#CP,7,5,0,100,1000,200,100,300,100");
    s3ext_apply(&s, &p, 1000);
    s.csc_connected = true;
    s.wheel_m = 5000;
    s3_msg_t cs = parse("#CS,2,7,1,-1,400,175,100,300,-1,-1,-1");
    s3ext_apply(&s, &cs, 1000);
    return s;
}

// #SB 绑定 / 解绑 / #SB?、G,B、MAC 的读写
static void test_bind(void)
{
    s3_msg_t m = parse("#SB,hr,AA:bb:0C:1d:EE:ff,Polar H10");
    assert(m.kind == S3_BIND && m.sb == S3_SB_HR && m.has_mac);
    assert(m.mac[0] == 0xAA && m.mac[1] == 0xBB && m.mac[2] == 0x0C && m.mac[5] == 0xFF);
    m = parse("#SB,pwr,01:02:03:04:05:06");
    assert(m.kind == S3_BIND && m.sb == S3_SB_PWR && m.has_mac && m.mac[5] == 6);
    m = parse("#SB,csc");
    assert(m.kind == S3_BIND && m.sb == S3_SB_CSC && !m.has_mac);
    m = parse("#SB,tpms");
    assert(m.kind == S3_BIND && m.sb == S3_SB_TPMS);
    assert(parse("#SB,xyz,01:02:03:04:05:06").kind == S3_NONE);   // 不认识的类
    assert(parse("#SB,hr,01:02:03:04:05").kind == S3_NONE);       // MAC 太短
    assert(parse("#SB,hr,01-02-03-04-05-06").kind == S3_NONE);    // 分隔符不对
    assert(parse("#SB,hr,0G:02:03:04:05:06").kind == S3_NONE);    // 不是十六进制
    assert(parse("#SB,").kind == S3_NONE);
    assert(parse("#SB?").kind == S3_BIND_QUERY);

    char b[64], mac[18];
    uint8_t a[6] = {0xC0, 0xFF, 0xEE, 0x00, 0x12, 0x9A};
    s3ext_mac_fmt(a, mac);
    assert(strcmp(mac, "C0:FF:EE:00:12:9A") == 0);
    assert(s3ext_fmt_bind(b, sizeof b, S3_SB_HR, a, S3_BS_CONN) > 0 && strcmp(b, "G,B,hr,C0:FF:EE:00:12:9A,2") == 0);
    assert(s3ext_fmt_bind(b, sizeof b, S3_SB_CSC, NULL, S3_BS_NONE) > 0 && strcmp(b, "G,B,csc,,0") == 0);
    assert(s3ext_fmt_bind(b, sizeof b, 9, a, 0) < 0);
    assert(s3ext_sb_find("pwr", 3) == S3_SB_PWR && s3ext_sb_find("pw", 2) == -1);
    assert(S3_CAPS & S3_CAP_BIND);

    // #SR,1 也清区间累计
    ride_state_t s = {0};
    s.zone_s[2] = 30;
    s.trip_km = 3;
    s3ext_reset_trip(&s);
    assert(s.zone_s[2] == 0 && s.trip_km == 0);
}

static void test_climb_view(void)
{
    ride_state_t s = climb_state();
    assert(s.climb_state == 2 && s.climb_done_m == 100 && s.climb_left_m == 300 && s.climb_ms == 1000);
    assert(climb_view_profile_ok(&s));
    // 已骑 100 m：往前 200 m（100→300）升 160−120 = 40 m → 20 %
    assert(near(s.grade_ahead, 20.0, 1e-3));

    // 两次 #CS 之间轮速走了 50 m：已骑 150、剩余 250，前方坡度跟着变（150→350：120→ 125 … 165）
    s.wheel_m += 50;
    climb_view_wheel(&s);
    assert(s.climb_done_m == 150 && s.climb_left_m == 250);
    assert(near(s.grade_ahead, (165.0 - 125.0) / 200 * 100, 1e-3));
    // 推进不超过剩余，剩余不为负
    s.wheel_m += 1000;
    climb_view_wheel(&s);
    assert(s.climb_left_m == 0 && s.climb_done_m == 100 + CLIMB_ADV_MAX_M);
    // 下一条 #CS 来了，以它为准重新推
    s3_msg_t cs = parse("#CS,2,7,1,-1,400,175,180,220,-1,-1,-1");
    s3ext_apply(&s, &cs, 2000);
    assert(s.climb_done_m == 180 && s.climb_left_m == 220);
    // 前方只剩不到 50 m：不给前方坡度（爬坡一期只有已爬的部分）
    s3_msg_t cs2 = parse("#CS,2,7,1,-1,400,175,370,30,-1,-1,-1");
    s3ext_apply(&s, &cs2, 3000);
    assert(isnan(s.grade_ahead));

    // 没有轮速传感器：不推进
    s = climb_state();
    s.csc_connected = false;
    s.wheel_m += 80;
    climb_view_wheel(&s);
    assert(s.climb_done_m == 100);
    // 剩余不知道（-1）时保持 -1
    s = climb_state();
    s3_msg_t cs3 = parse("#CS,2,7,1,-1,-1,-1,100,-1,-1,-1,-1");
    s3ext_apply(&s, &cs3, 1000);
    s.wheel_m += 30;
    climb_view_wheel(&s);
    assert(s.climb_left_m == -1 && s.climb_done_m == 130);
    // 登顶（状态 3）不再推进
    s = climb_state();
    s3_msg_t top = parse("#CS,3,7,1,-1,400,175,400,0,-1,-1,-1");
    s3ext_apply(&s, &top, 1000);
    s.wheel_m += 30;
    climb_view_wheel(&s);
    assert(s.climb_done_m == 400);

    // 剖面号对不上：先不画，前方坡度不知道；新的 #CP 到了再对上
    s = climb_state();
    s3_msg_t cs8 = parse("#CS,2,8,2,-1,600,60,50,550,-1,-1,-1");
    s3ext_apply(&s, &cs8, 1000);
    assert(!climb_view_profile_ok(&s) && isnan(s.grade_ahead));
    s3_msg_t p8 = parse("#CP,8,3,0,300,500,180,180");
    s3ext_apply(&s, &p8, 1000);
    assert(climb_view_profile_ok(&s) && near(s.grade_ahead, 6.0, 1e-3));

    // 过期：5 秒没 #CS 读数不显示
    assert(climb_view_live(&s, 1000 + S3_STALE_MS));
    assert(!climb_view_live(&s, 1001 + S3_STALE_MS));

    // #CC 全清
    s3_msg_t cc = parse("#CC");
    s3ext_apply(&s, &cc, 1000);
    assert(s.climb_state == 0 && s.profile_n == 0 && !climb_view_profile_ok(&s) && isnan(s.grade_ahead));
    assert(!climb_view_live(&s, 1000));

    // 坡度：质量 0 或 5 秒没更新 = 不知道
    s3_msg_t g = parse("#CG,-42,2");
    s3ext_apply(&s, &g, 10000);
    assert(near(climb_view_grade(&s, 12000), -4.2, 1e-4));
    assert(isnan(climb_view_grade(&s, 10000 + S3_STALE_MS + 1)));
    s3_msg_t g0 = parse("#CG,30,0");
    s3ext_apply(&s, &g0, 10000);
    assert(isnan(climb_view_grade(&s, 10000)));
}

static void test_apply_misc(void)
{
    ride_state_t s = {0};
    s.req_mode = s.req_dial = s.req_dial_mode = -1;
    s3_msg_t m = parse("#SM,1");
    s3ext_apply(&s, &m, 0);
    assert(s.req_mode == 1);
    m = parse("#SD,1,5");
    s3ext_apply(&s, &m, 0);
    assert(s.req_dial_mode == 1 && s.req_dial == 5);
    m = parse("#SG,12345,14,9,5,320");
    s3ext_apply(&s, &m, 777);
    assert(s.gps_ms == 777 && s.alt_ok && near(s.alt_m, 1234.5, 1e-3) && s.gps_sats == 14 && near(s.hdop, 0.9, 1e-6));
    assert(s.gps_acc_m == 5 && s.asc_m == 320);
    m = parse("#SG,-1,-1,-1,-1,-1");
    s3ext_apply(&s, &m, 778);
    assert(!s.alt_ok && s.hdop < 0 && s.asc_m == -1);
    s.trip_km = 5;
    s.ride_s = 100;
    s.max_kmh = 40;
    s3ext_reset_trip(&s);
    assert(s.trip_km == 0 && s.ride_s == 0 && s.max_kmh == 0);
}

// #SP、#SP?：解析和写请求（应用、存 NVS、回报在 app.c / s3link.c）
static void test_pal(void)
{
    s3_msg_t m = parse("#SP,2,3,1");
    assert(m.kind == S3_PAL && m.mode == 2 && m.dial == 3 && m.pal == 1);
    assert(parse("#SP?").kind == S3_PAL_QUERY);
    assert(parse("#SP,2,3").kind == S3_NONE && parse("#SP,2,3,-1").kind == S3_NONE && parse("#SP,2,3,100").kind == S3_NONE);
    assert(parse("#SP??").kind == S3_NONE && parse("#SP,2,3,1,0").kind == S3_NONE);
    ride_state_t s = {0};
    s.req_pal = s.req_pal_mode = s.req_pal_dial = -1;
    s3ext_apply(&s, &m, 0);
    assert(s.req_pal_mode == 2 && s.req_pal_dial == 3 && s.req_pal == 1);
    char b[32];
    assert(s3ext_fmt_pal(b, sizeof b, 2, 3, 1) == 9 && strcmp(b, "G,P,2,3,1") == 0);
    assert(s3ext_fmt_pal(b, 5, 2, 3, 1) < 0);   // 截断不发
}

// V,：变化或 60 秒才发，mV 单独变不算；连上 / 订阅后马上发
static void test_batt(void)
{
    ride_state_t s = {0};
    s.sys_batt = true;
    s.sys_batt_pct = 76;
    s.sys_batt_v = 3.95f;
    s.sys_usb = true;
    char b[32];
    s3_batt_t t;
    s3ext_batt_reset(&t);
    assert(s3ext_batt_due(&t, &s, 1000, b, sizeof b) > 0 && strcmp(b, "V,76,0,1,3950") == 0);
    assert(s3ext_batt_due(&t, &s, 2000, b, sizeof b) == 0);
    s.sys_batt_v = 3.94f;                                       // 只有 mV 变：不发
    assert(s3ext_batt_due(&t, &s, 3000, b, sizeof b) == 0);
    s.sys_charging = true;                                      // 开始充电：马上发
    assert(s3ext_batt_due(&t, &s, 4000, b, sizeof b) > 0 && strcmp(b, "V,76,1,1,3940") == 0);
    assert(s3ext_batt_due(&t, &s, 4000 + S3_BATT_EVERY_MS - 1, b, sizeof b) == 0);
    assert(s3ext_batt_due(&t, &s, 4000 + S3_BATT_EVERY_MS, b, sizeof b) > 0);   // 60 秒一次
    s.sys_batt_pct = 75;
    assert(s3ext_batt_due(&t, &s, 4000 + S3_BATT_EVERY_MS + 1000, b, sizeof b) > 0 && strncmp(b, "V,75,", 5) == 0);
    s3ext_batt_reset(&t);                                       // 重新连上
    assert(s3ext_batt_due(&t, &s, 4000 + S3_BATT_EVERY_MS + 2000, b, sizeof b) > 0);
    ride_state_t none = {0};                                    // 没接电池
    assert(s3ext_fmt_batt(b, sizeof b, &none) > 0 && strcmp(b, "V,-1,0,0,-1") == 0);
    // V, 是原协议通知，没收过 #SH 也能发
    s3_link_t l;
    s3ext_link_reset(&l);
    assert(s3ext_link_may_send(&l, "V,76,0,1,3950"));
}

// ---- 共享测试向量 test/vectors/s3ext.txt（App 的 :core 测试读同一个文件）----
static const char *field(const char *exp, const char *key, char *out, size_t cap)
{
    // 在「类型 k=v k=v」里找 key=，值拷到 out；没有返回 NULL
    size_t kl = strlen(key);
    for (const char *p = strchr(exp, ' '); p; p = strchr(p + 1, ' ')) {
        if (strncmp(p + 1, key, kl) == 0 && p[1 + kl] == '=') {
            const char *v = p + 2 + kl, *e = strchr(v, ' ');
            size_t n = e ? (size_t)(e - v) : strlen(v);
            if (n >= cap) n = cap - 1;
            memcpy(out, v, n);
            out[n] = 0;
            return out;
        }
    }
    return NULL;
}

static int ifield(const char *exp, const char *key)
{
    char b[64];
    assert(field(exp, key, b, sizeof b));
    return atoi(b);
}

static bool kind_is(const char *exp, const char *k)
{
    size_t n = strlen(k);
    return strncmp(exp, k, n) == 0 && (exp[n] == 0 || exp[n] == ' ');
}

// up：仪表解析出来要和期望一致
static void vec_up(const char *text, const char *exp)
{
    s3_msg_t m = parse(text);
    char b[96];
    if (kind_is(exp, "legacy")) {
        assert(!is_ext(text));
    } else if (kind_is(exp, "none")) {
        assert(m.kind == S3_NONE);
    } else if (kind_is(exp, "hello")) {
        assert(m.kind == S3_HELLO && m.proto == ifield(exp, "proto"));
        assert(strcmp(m.app_ver, field(exp, "app", b, sizeof b)) == 0);
    } else if (kind_is(exp, "mode")) {
        assert(m.kind == S3_MODE && m.mode == ifield(exp, "mode"));
    } else if (kind_is(exp, "dial")) {
        assert(m.kind == S3_DIAL && m.mode == ifield(exp, "mode") && m.dial == ifield(exp, "dial"));
    } else if (kind_is(exp, "pal")) {
        assert(m.kind == S3_PAL && m.mode == ifield(exp, "mode") && m.dial == ifield(exp, "dial") && m.pal == ifield(exp, "pal"));
    } else if (kind_is(exp, "pal_query")) {
        assert(m.kind == S3_PAL_QUERY);
    } else if (kind_is(exp, "dlist_query")) {
        assert(m.kind == S3_DLIST_QUERY);
    } else if (kind_is(exp, "dlist")) {
        char h[80];
        field(exp, "hex", h, sizeof h);
        assert(m.kind == S3_DLIST && m.mode == ifield(exp, "mode") && m.dl_total == ifield(exp, "total"));
        assert(m.dl_off == ifield(exp, "off") && m.dl_n == (int)strlen(h) / 2);
        for (int i = 0; i < m.dl_n; i++) {
            unsigned x;
            assert(sscanf(h + i * 2, "%2x", &x) == 1 && m.dl[i] == x);
        }
    } else if (kind_is(exp, "set_query")) {
        assert(m.kind == S3_SET_QUERY);
    } else if (kind_is(exp, "set")) {
        assert(m.kind == S3_SET && strcmp(m.key, field(exp, "key", b, sizeof b)) == 0);
        assert(strcmp(m.val, field(exp, "val", b, sizeof b)) == 0);
    } else if (kind_is(exp, "sub")) {
        assert(m.kind == S3_SUB && m.mask == ifield(exp, "mask"));
    } else if (kind_is(exp, "reset")) {
        assert(m.kind == S3_RESET && m.item == ifield(exp, "item"));
    } else if (kind_is(exp, "gps")) {
        assert(m.kind == S3_GPS && m.gps[0] == ifield(exp, "alt_dm") && m.gps[1] == ifield(exp, "sats"));
        assert(m.gps[2] == ifield(exp, "hdop_x10") && m.gps[3] == ifield(exp, "acc_m") && m.gps[4] == ifield(exp, "asc_m"));
    } else if (kind_is(exp, "grade")) {
        assert(m.kind == S3_GRADE && m.grade_x10 == ifield(exp, "x10") && m.grade_q == ifield(exp, "q"));
    } else if (kind_is(exp, "climb")) {
        // 字段顺序同 #CS：st pid n m len avg_x10 done left asc_left left_avg_x10 to_start
        static const char *k[11] = {"st", "pid", "n", "m", "len", "avg_x10", "done", "left", "asc_left", "left_avg_x10", "to_start"};
        assert(m.kind == S3_CLIMB);
        for (int i = 0; i < 11; i++) assert(m.cs[i] == ifield(exp, k[i]));
    } else if (kind_is(exp, "profile")) {
        // dm=绝对海拔 dm，/ 分隔
        assert(m.kind == S3_PROFILE && m.pid == ifield(exp, "pid") && m.n == ifield(exp, "n"));
        assert(m.start_m == ifield(exp, "start") && m.step_m == ifield(exp, "step"));
        char d[400];
        assert(field(exp, "dm", d, sizeof d));
        const char *q = d;
        for (int i = 0; i < m.n; i++) {
            assert(atoi(q) == m.dm[i]);
            q = strchr(q, '/');
            assert((i == m.n - 1) == (q == NULL));
            if (q) q++;
        }
    } else if (kind_is(exp, "note")) {
        assert(m.kind == S3_NOTE && m.note_id == ifield(exp, "id") && m.note_app == ifield(exp, "app") &&
               m.note_flags == ifield(exp, "flags"));
    } else if (kind_is(exp, "note_clear")) {
        assert(m.kind == S3_NOTE_CLEAR);
    } else if (kind_is(exp, "ring")) {
        bool ex = strstr(exp, " exit=") != NULL;
        assert(m.kind == S3_RING && m.ring == ifield(exp, "ring") && m.ring_has_exit == ex);
        if (ex) assert(m.ring_exit == ifield(exp, "exit"));
    } else if (kind_is(exp, "climb_clear")) {
        assert(m.kind == S3_CLIMB_CLEAR);
    } else if (kind_is(exp, "bind_query")) {
        assert(m.kind == S3_BIND_QUERY);
    } else if (kind_is(exp, "bind")) {
        char t[24], mac[18] = "";
        assert(m.kind == S3_BIND && m.sb == s3ext_sb_find(field(exp, "sb", t, sizeof t), strlen(t)));
        if (m.has_mac) s3ext_mac_fmt(m.mac, mac);
        assert(strcmp(mac, field(exp, "mac", t, sizeof t)) == 0);
    } else {
        printf("vector: unknown kind %s\n", exp);
        assert(0);
    }
}

static void slash3(const char *s, int v[3]) { assert(sscanf(s, "%d/%d/%d", &v[0], &v[1], &v[2]) == 3); }

// down：仪表格式化出来要正好是这条文本。返回 false = 这一类的格式化不在 s3ext.c，跳过
static bool vec_down(const char *text, const char *exp)
{
    char b[256], f[64];
    int r = -1;
    if (kind_is(exp, "hello")) {
        s3_hello_t h = {.fw = field(exp, "fw", f, sizeof f), .mode = ifield(exp, "mode")};
        char t[16];
        slash3(field(exp, "dials", t, sizeof t), h.dial);
        slash3(field(exp, "counts", t, sizeof t), h.count);
        assert(ifield(exp, "proto") == S3_PROTO);
        assert(strtol(field(exp, "caps", t, sizeof t), NULL, 16) == S3_CAPS);   // 向量里的 caps 就是这一版固件的
        r = s3ext_fmt_hello(b, sizeof b, &h);
    } else if (kind_is(exp, "dlist")) {
        uint8_t l[S3_DL_MAX] = {0};
        char h[80];
        field(exp, "hex", h, sizeof h);
        int off = ifield(exp, "off");
        for (int i = 0; h[i * 2]; i++) {
            unsigned x;
            assert(sscanf(h + i * 2, "%2x", &x) == 1);
            l[off + i] = (uint8_t)x;
        }
        r = s3ext_fmt_dlist(b, sizeof b, ifield(exp, "mode"), ifield(exp, "custom"), l, ifield(exp, "total"), off);
    } else if (kind_is(exp, "pal")) {
        r = s3ext_fmt_pal(b, sizeof b, ifield(exp, "mode"), ifield(exp, "dial"), ifield(exp, "pal"));
    } else if (kind_is(exp, "set")) {
        s3_cfg_t c;
        s3cfg_defaults(&c);
        int k = s3cfg_find(field(exp, "key", f, sizeof f));
        assert(k >= 0);
        char v[64];
        field(exp, "val", v, sizeof v);
        assert(s3cfg_set(&c, k, v));
        r = s3cfg_fmt(b, sizeof b, &c, k);
    } else if (kind_is(exp, "batt")) {
        ride_state_t s = {0};
        int pct = ifield(exp, "pct"), mv = ifield(exp, "mv");
        s.sys_batt = pct >= 0;
        s.sys_batt_pct = pct;
        s.sys_batt_v = mv / 1000.0f;
        s.sys_charging = ifield(exp, "chg");
        s.sys_usb = ifield(exp, "usb");
        r = s3ext_fmt_batt(b, sizeof b, &s);
    } else if (kind_is(exp, "bind")) {
        char t[24], m[24];
        uint8_t mac[6];
        field(exp, "mac", m, sizeof m);
        bool has = m[0] != 0;
        if (has) assert(s3ext_mac_parse(m, strlen(m), mac));
        field(exp, "sb", t, sizeof t);
        r = s3ext_fmt_bind(b, sizeof b, s3ext_sb_find(t, strlen(t)), has ? mac : NULL, ifield(exp, "state"));
    } else if (kind_is(exp, "mapstyle")) {
        uint16_t tok;
        if (ifield(exp, "tok") == 0) {
            r = s3ext_fmt_mapstyle(b, sizeof b, NULL, &tok);
        } else {
            s3_mapstyle_t m = {.x = ifield(exp, "x"), .y = ifield(exp, "y"), .w = ifield(exp, "w"), .h = ifield(exp, "h"),
                               .clip_r = ifield(exp, "clip"), .car_x = ifield(exp, "cx"), .car_y = ifield(exp, "cy"),
                               .m_px = ifield(exp, "mpx100") / 100.0f, .route_w = ifield(exp, "rw"), .edge_w = ifield(exp, "ew"),
                               .passed_w = ifield(exp, "pw")};
            char t[64];
            unsigned c[4];
            assert(sscanf(field(exp, "col", t, sizeof t), "%x/%x/%x/%x", &c[0], &c[1], &c[2], &c[3]) == 4);
            for (int i = 0; i < 4; i++) m.col[i] = c[i];
            m.off = (uint32_t)strtoul(field(exp, "off", t, sizeof t), NULL, 16);
            m.route = (uint32_t)strtoul(field(exp, "route", t, sizeof t), NULL, 16);
            m.edge = (uint32_t)strtoul(field(exp, "edge", t, sizeof t), NULL, 16);
            m.passed = (uint32_t)strtoul(field(exp, "passed", t, sizeof t), NULL, 16);
            int fl = ifield(exp, "flags");
            m.show_passed = fl & 1;
            m.dest = (fl & 2) != 0;
            r = s3ext_fmt_mapstyle(b, sizeof b, &m, &tok);
            // 视角号（fmt 2 全彩帧的 tok）：只算视角，不算颜色；手机 FullColor.gtok 读同一条向量
            char g[16];
            if (field(exp, "gtok", g, sizeof g)[0]) {
                assert(s3ext_mapstyle_gtok(&m) == atoi(g));
                s3_mapstyle_t m2 = m;
                m2.col[0] ^= 0x10101;
                m2.route ^= 0xFF;
                assert(s3ext_mapstyle_gtok(&m2) == atoi(g));   // 换配色不变
                m2.m_px *= 2;
                assert(s3ext_mapstyle_gtok(&m2) != atoi(g));   // 比例尺变了就变
            }
        }
        assert(tok == ifield(exp, "tok"));
    } else if (kind_is(exp, "wheel")) {
        ride_state_t s = {0};
        s.wheel_m = (float)ifield(exp, "m");
        r = s3ext_fmt_wheel(b, sizeof b, &s);
    } else {
        return false;   // G,M G,D（s3link.c）、G,PE G,KE G,BE（常量）、G,LR（App 侧解析）、none（App 侧的事）
    }
    if (r <= 0 || strcmp(b, text) != 0) printf("vector down: want %s got %s\n", text, b);
    assert(r > 0 && strcmp(b, text) == 0);
    return true;
}

static void test_vectors(void)
{
    // 向量文件在本测试文件旁边的 vectors/ 里
    char path[512];
    const char *slash = strrchr(__FILE__, '/');
    snprintf(path, sizeof path, "%.*svectors/s3ext.txt", slash ? (int)(slash - __FILE__ + 1) : 0, __FILE__);
    FILE *fp = fopen(path, "r");
    if (!fp) perror(path);
    assert(fp);
    char line[512];
    int up = 0, down = 0, skipped = 0;
    while (fgets(line, sizeof line, fp)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!line[0] || line[0] == '#') continue;
        char *a = strchr(line, '|'), *c = a ? strchr(a + 1, '|') : NULL;
        assert(a && c);
        *a = *c = 0;
        if (strcmp(line, "up") == 0) {
            vec_up(a + 1, c + 1);
            up++;
        } else {
            assert(strcmp(line, "down") == 0);
            if (vec_down(a + 1, c + 1)) down++;
            else skipped++;
        }
    }
    fclose(fp);
    printf("vectors: up %d, down %d, skipped %d\n", up, down, skipped);
    assert(up >= 20 && down >= 9);
}

static void test_cfg(void)
{
    s3_cfg_t c;
    s3cfg_defaults(&c);
    assert(c.v[S3K_WHL] == 2105 && c.v[S3K_KG] == 700 && c.v[S3K_FTP] == 0 && c.dt[0] == 0);
    assert(s3cfg_find("whl") == S3K_WHL && s3cfg_find("dt") == S3K_DT && s3cfg_find("gr") == S3K_GR);
    assert(s3cfg_find("nope") == -1);
    // 车内温度偏移 ctof：x10 ℃，默认 60，0–200
    assert(c.v[S3K_CTOF] == 60 && s3cfg_find("ctof") == S3K_CTOF);
    assert(s3cfg_set(&c, S3K_CTOF, "0") && s3cfg_set(&c, S3K_CTOF, "125") && !s3cfg_set(&c, S3K_CTOF, "201"));
    assert(!s3cfg_set(&c, S3K_CTOF, "-5") && c.v[S3K_CTOF] == 125);
    // 油箱 tank、默认油耗 l100：默认 0 = 没填（续航「--」/ 按 8.0），填了要在范围内
    assert(c.v[S3K_TANK] == 0 && c.v[S3K_L100] == 0 && s3cfg_find("l100") == S3K_L100);
    assert(s3cfg_set(&c, S3K_TANK, "55") && c.v[S3K_TANK] == 55 && s3cfg_set(&c, S3K_TANK, "0"));
    assert(!s3cfg_set(&c, S3K_TANK, "10") && !s3cfg_set(&c, S3K_TANK, "151"));
    assert(s3cfg_set(&c, S3K_L100, "72") && !s3cfg_set(&c, S3K_L100, "20") && !s3cfg_set(&c, S3K_L100, "301"));
    // 夜间亮度 brn（G2）：默认 30，0 = 关自动亮度，其余 5–100
    assert(c.v[S3K_BRN] == 30 && s3cfg_find("brn") == S3K_BRN);
    assert(s3cfg_set(&c, S3K_BRN, "0") && s3cfg_set(&c, S3K_BRN, "15") && !s3cfg_set(&c, S3K_BRN, "3") && !s3cfg_set(&c, S3K_BRN, "101"));

    assert(s3cfg_set(&c, S3K_WHL, "2096") && c.v[S3K_WHL] == 2096);
    assert(!s3cfg_set(&c, S3K_WHL, "999") && !s3cfg_set(&c, S3K_WHL, "20x") && c.v[S3K_WHL] == 2096);
    assert(s3cfg_set(&c, S3K_FTP, "0") && s3cfg_set(&c, S3K_FTP, "260") && !s3cfg_set(&c, S3K_FTP, "-5"));
    assert(!s3cfg_set(&c, S3K_BR, "0") && s3cfg_set(&c, S3K_BR, "5"));

    // 齿比：牙盘从小到大，飞轮从大到小，不管发来的顺序
    assert(s3cfg_set(&c, S3K_DT, "50/34:11/12/13/15/17/19/21/24/27/30/34"));
    uint8_t f[3], r[13], nf, nr;
    assert(s3cfg_parse_dt(c.dt, f, &nf, r, &nr));
    assert(nf == 2 && f[0] == 34 && f[1] == 50 && nr == 11 && r[0] == 34 && r[10] == 11);
    assert(!s3cfg_set(&c, S3K_DT, "34/50"));                 // 没有冒号
    assert(!s3cfg_set(&c, S3K_DT, "30/34/39/50:11"));        // 牙盘最多 3 个
    assert(!s3cfg_set(&c, S3K_DT, "34/50:11/12/13/14/15/16/17/18/19/21/23/25/28/32"));  // 飞轮最多 13
    assert(!s3cfg_set(&c, S3K_DT, "34/:11"));
    assert(s3cfg_set(&c, S3K_GR, "3500/2100/1400") && !s3cfg_set(&c, S3K_GR, "1/2/3/4/5/6/7/8/9"));

    char b[96];
    s3cfg_fmt(b, sizeof b, &c, S3K_WHL);
    assert(strcmp(b, "G,K,whl,2096") == 0);
    s3cfg_fmt(b, sizeof b, &c, S3K_DT);
    assert(strcmp(b, "G,K,dt,50/34:11/12/13/15/17/19/21/24/27/30/34") == 0);
    s3cfg_fmt(b, sizeof b, &c, S3K_AL_COOL);
    assert(strcmp(b, "G,K,al_cool,0") == 0);
}

// B5：#SN 通知、日夜合成
static void test_nav_alive(void)
{
    assert(parse("#SA").kind == S3_NAV_ALIVE);
    assert(parse(" #SA ").kind == S3_NAV_ALIVE);
    assert(parse("#SA,1").kind == S3_NONE);
    assert(s3ext_is_ext((const uint8_t *)"#SA", 3));

    ride_state_t s = {0};
    s.phone_connected = true;
    s3ext_apply(&s, &(s3_msg_t){.kind = S3_NAV_ALIVE}, 1000);
    assert(s.nav_alive_ms == 0);                 // 导航开始前来的不算
    s.nav_active = true;
    s.nav_dir = 'R';
    s.phone_msg_ms = 1000;
    assert(!ride_nav_stale(&s, 5000));           // 还没收到过心跳：只按 6 秒没消息判断
    assert(ride_nav_stale(&s, 7001));
    s3ext_apply(&s, &(s3_msg_t){.kind = S3_NAV_ALIVE}, 2000);
    assert(s.nav_alive_ms == 2000);
    s.phone_msg_ms = 9000;                       // App 还在发车速、心跳
    assert(!ride_nav_stale(&s, 8000));
    assert(ride_nav_stale(&s, 8001));            // 高德 6 秒没出导航：数据中断
    s.nav_dir = 'A';
    assert(!ride_nav_stale(&s, 8001));           // 到达页不发心跳，不算
    s.nav_dir = 'R';
    s.cruise = true;
    assert(!ride_nav_stale(&s, 8001));           // 巡航同理
    s.cruise = false;
    s.phone_connected = false;
    assert(!ride_nav_stale(&s, 8001));           // 断开有自己的提示
    s.phone_connected = true;
    phone_nav_reset(&s);
    assert(s.nav_alive_ms == 0);                 // 导航结束（C、断开）清掉，下一段导航重新等心跳
}

static void test_note_night(void)
{
    s3_msg_t m = parse("#SN,7,1,0");
    assert(m.kind == S3_NOTE && m.note_id == 7 && m.note_app == 1 && m.note_flags == 0);
    m = parse(" #SN,255,5,1 ");
    assert(m.kind == S3_NOTE && m.note_id == 255 && m.note_app == 5 && m.note_flags == 1);
    assert(parse("#SN,0").kind == S3_NOTE_CLEAR);
    assert(parse("#SN,0,1,0").kind == S3_NONE);    // 编号 0 只有收起一种写法
    assert(parse("#SN,7,1").kind == S3_NONE);      // 少字段
    assert(parse("#SN,7,1,0,3").kind == S3_NONE);  // 多字段
    assert(parse("#SN,256,1,0").kind == S3_NONE);
    assert(parse("#SN,7,256,0").kind == S3_NONE);
    assert(parse("#SN,7,1,-1").kind == S3_NONE);
    assert(parse("#SN").kind == S3_NONE && parse("#SN,").kind == S3_NONE);
    assert(s3ext_is_ext((const uint8_t *)"#SN,0", 5));

    ride_state_t s = {0};
    s.phone_connected = true;
    m = parse("#SN,9,9,1");   // 不认识的 App 代码当 0
    s3ext_apply(&s, &m, 1000);
    assert(s.note_on && s.note_id == 9 && s.note_app == 0 && s.note_flags == 1 && s.note_ms == 1000);
    assert(s3ext_note_live(&s, 1000) && s3ext_note_live(&s, 1000 + S3_NOTE_SHOW_MS - 1));
    assert(!s3ext_note_live(&s, 1000 + S3_NOTE_SHOW_MS));
    s.phone_connected = false;    // 断开收起
    assert(!s3ext_note_live(&s, 2000));
    s.phone_connected = true;
    m = parse("#SN,0");
    s3ext_apply(&s, &m, 2000);
    assert(!s.note_on && !s3ext_note_live(&s, 2000));
    m = parse("#SN,10,2,0");
    s3ext_apply(&s, &m, 3000);
    assert(s.note_app == 2 && s3ext_note_live(&s, 3000));
    assert(S3_CAPS & S3_CAP_NOTE);
    assert(S3_CAPS == 0x1fc0ef);

    // 日夜：nig 0 跟手机，1 白天，2 夜间
    assert(s3ext_night(0, false, true) == -1);
    assert(s3ext_night(0, true, true) == 1 && s3ext_night(0, true, false) == 0);
    assert(s3ext_night(1, true, true) == 0 && s3ext_night(1, false, false) == 0);
    assert(s3ext_night(2, true, false) == 1 && s3ext_night(2, false, false) == 1);
}

// #SC 环岛：旋向 0..2，出口转角 -180..180，不能多也不能少
static void test_ring(void)
{
    s3_msg_t m = parse("#SC,0");
    assert(m.kind == S3_RING && m.ring == 0 && !m.ring_has_exit);
    m = parse("#SC,1");
    assert(m.kind == S3_RING && m.ring == 1 && !m.ring_has_exit);
    m = parse("#SC,2,-90");
    assert(m.kind == S3_RING && m.ring == 2 && m.ring_has_exit && m.ring_exit == -90);
    m = parse("#SC,1,180");
    assert(m.kind == S3_RING && m.ring_exit == 180);
    assert(parse("#SC,0,90").kind == S3_NONE);     // 不是环岛不带出口
    assert(parse("#SC,3").kind == S3_NONE);
    assert(parse("#SC,1,181").kind == S3_NONE);
    assert(parse("#SC,1,-181").kind == S3_NONE);
    assert(parse("#SC,1,90,3").kind == S3_NONE);
    assert(parse("#SC").kind == S3_NONE && parse("#SC,").kind == S3_NONE);
    assert(s3ext_is_ext((const uint8_t *)"#SC,1", 5));

    ride_state_t s = {0};
    m = parse("#SC,1,90");
    s3ext_apply(&s, &m, 0);
    assert(s.nav_ring == 1 && s.nav_ring_has_exit && s.nav_ring_exit == 90);
    m = parse("#SC,2");
    s3ext_apply(&s, &m, 0);
    assert(s.nav_ring == 2 && !s.nav_ring_has_exit && s.nav_ring_exit == 0);
    m = parse("#SC,0");
    s3ext_apply(&s, &m, 0);
    assert(s.nav_ring == 0 && !s.nav_ring_has_exit);
}

int main(void)
{
    test_legacy_untouched();
    test_ring();
    test_parse_s();
    test_parse_c();
    test_link_gate();
    test_fmt();
    test_climb_view();
    test_bind();
    test_apply_misc();
    test_cfg();
    test_pal();
    test_batt();
    test_note_night();
    test_nav_alive();
    test_vectors();
    puts("test_s3ext ok");
    return 0;
}
