#include "obd_sess.h"
#include <stdio.h>
#include <string.h>

// 在路上的请求是哪一类
enum { K_INIT, K_POLL, K_PROBE_RV, K_PROBE };

// 初始化步骤（docs/obd-adapter.md 7.2）
enum {
    S_WS, S_E0, S_L0, S_S0, S_H0, S_AT1, S_I, S_RV, S_SP, S_0100, S_DPN,
    S_SH, S_CRA, S_VER, S_AR, S_UNSH,           // 锁定发动机电脑；锁了不通就撤回
    S_T20, S_T40, S_T60, S_T80, S_TA0, S_TC0,   // 其余支持表：锁定之后读，读到的就是以后真正问得到的
    S_END,
};

#define INIT_STALL_MS 60000

static const struct { uint8_t pid; uint16_t period; } TASK_DEF[OT_N] = {
    [OT_FAST] = {0x0C, 100},  [OT_SPD] = {0x0D, 100},  [OT_THR] = {0x11, 200},  [OT_GEAR] = {0xA4, 500},
    [OT_COOL] = {0x05, 2000}, [OT_IAT] = {0x0F, 2000}, [OT_VOLT] = {0x42, 2000}, [OT_FUEL] = {0x2F, 5000},
    [OT_AMB] = {0x46, 30000}, [OT_FTYPE] = {0x51, 1000}, [OT_ODO] = {0xA6, 60000},
    [OT_LOAD] = {0x04, 200}, [OT_MAF] = {0x10, 1000},
};

static bool sup(const obd_sess_t *s, uint8_t pid) { return elm_pid_supported(s->bm, pid); }
static bool can29(const obd_sess_t *s) { return s->proto == 7 || s->proto == 9; }

static void send_cmd(obd_sess_t *s, int kind, const char *cmd, int tmo, int64_t now)
{
    snprintf(s->cmd, sizeof s->cmd, "%s", cmd);
    s->kind = kind;
    s->inflight = true;
    s->sent_ms = now;
    s->tmo_ms = tmo;
    s->send(s->cmd, s->ctx);
}

static void resend(obd_sess_t *s, int64_t now)
{
    s->inflight = true;
    s->sent_ms = now;
    s->send(s->cmd, s->ctx);
}

static void clear_vals(obd_sess_t *s, bool keep_volt)
{
    obd_vals_t v = s->v;
    memset(&s->v, 0, sizeof s->v);
    s->v.fuel_type = v.fuel_type;
    s->v.rpm_pid = v.rpm_pid;
    if (keep_volt) {
        s->v.has_volt = v.has_volt;
        s->v.volt = v.volt;
    }
    s->vseq++;
}

// ---------- 初始化 ----------

static void init_send(obd_sess_t *s, int64_t now);

static void restart_init(obd_sess_t *s, int64_t now)
{
    s->phase = OBD_PH_INIT;
    s->step = S_WS;
    s->locked = s->split = false;
    s->fail_run = s->tmo_run = s->garble_run = s->merge_bad = 0;
    s->init_ms = now;
    s->inflight = false;
    init_send(s, now);
}

static void enter_live(obd_sess_t *s, int64_t now);
static void enter_noecu(obd_sess_t *s, int64_t now);

// 第 step 步发什么；不适用返回 false（跳过）
static bool step_cmd(obd_sess_t *s, char *c, size_t n, int *tmo)
{
    static const char *const AT[] = {
        [S_WS] = "ATWS", [S_E0] = "ATE0", [S_L0] = "ATL0", [S_S0] = "ATS0",
        [S_H0] = "ATH0", [S_AT1] = "ATAT1", [S_I] = "ATI", [S_RV] = "ATRV", [S_DPN] = "ATDPN", [S_AR] = "ATAR",
    };
    *tmo = OBD_TMO_AT_MS;
    switch (s->step) {
    case S_SP:
        if (s->saved_proto) snprintf(c, n, "ATSPA%X", s->saved_proto);   // 先试上次的，不行适配器自己搜
        else snprintf(c, n, "ATSP0");
        return true;
    case S_0100:
        snprintf(c, n, "0100");
        *tmo = s->saved_proto ? OBD_TMO_SEARCH_SAVED_MS : OBD_TMO_SEARCH_MS;
        return true;
    case S_T20: case S_T40: case S_T60: case S_T80: case S_TA0: case S_TC0: {
        int k = s->step - S_T20 + 1;   // 支持表下标
        if (!sup(s, (uint8_t)(k * 0x20))) return false;   // 上一张表说没有下一张
        snprintf(c, n, "01%02X", k * 0x20);
        *tmo = OBD_TMO_TABLE_MS;
        return true;
    }
    case S_SH:
        if (!elm_proto_can(s->proto)) return false;   // K 线、J1850 车不锁
        snprintf(c, n, can29(s) ? "ATSHDA10F1" : "ATSH7E0");
        return true;
    case S_CRA:
        if (!elm_proto_can(s->proto)) return false;
        snprintf(c, n, can29(s) ? "ATCRA18DAF110" : "ATCRA7E8");
        return true;
    case S_VER:
        if (!elm_proto_can(s->proto)) return false;
        snprintf(c, n, "0100");
        *tmo = OBD_TMO_TABLE_MS;
        return true;
    case S_AR:
        if (s->locked || !elm_proto_can(s->proto)) return false;
        snprintf(c, n, "%s", AT[S_AR]);
        return true;
    case S_UNSH:
        if (s->locked || !elm_proto_can(s->proto)) return false;
        snprintf(c, n, can29(s) ? "ATSH18DB33F1" : "ATSH7DF");
        return true;
    default:
        if (s->step < S_END && AT[s->step]) {
            snprintf(c, n, "%s", AT[s->step]);
            return true;
        }
        return false;
    }
}

static void init_send(obd_sess_t *s, int64_t now)
{
    char c[24];
    int tmo;
    while (s->step < S_END && !step_cmd(s, c, sizeof c, &tmo)) s->step++;
    if (s->step >= S_END) {
        s->tables_done = true;
        enter_live(s, now);
        return;
    }
    send_cmd(s, K_INIT, c, tmo, now);
}

static void init_next(obd_sess_t *s, int step, int64_t now)
{
    s->inflight = false;
    s->step = step;
    init_send(s, now);
}

// 回包里拿支持表 pid，拿到返回 true
static bool take_table(obd_sess_t *s, const char *txt, uint8_t pid)
{
    elm_val_t v[8];
    int n = elm_parse_01(txt, v, 8);
    for (int i = 0; i < n; i++)
        if (v[i].pid == pid) {
            s->bm[pid / 0x20] = elm_bm_word(&v[i]);
            return true;
        }
    return false;
}

static void init_frame(obd_sess_t *s, const char *txt, elm_kind_t k, int64_t now)
{
    if (k == ELM_R_BANNER && s->step != S_WS && s->step != S_I) {   // 适配器自己重启了
        restart_init(s, now);
        return;
    }
    switch (s->step) {
    case S_I:
        s->adapter_ok = true;
        break;
    case S_RV: {
        float v;
        s->atrv_ok = elm_parse_volt(txt, &v);
        if (s->atrv_ok) {
            s->v.has_volt = true;
            s->v.volt = v;
            s->vseq++;
        }
        break;
    }
    case S_0100:
        if (k == ELM_R_DATA && take_table(s, txt, 0x00)) {
            s->bm_ok = true;
            s->ecu_ms = now;
            break;
        }
        if (k == ELM_R_DATA) return;   // 不是 0100 的回答（迟到的旧包）：接着等
        enter_noecu(s, now);           // NO DATA、UNABLE TO CONNECT、BUS INIT ERROR：车没上电
        return;
    case S_DPN: {
        int p = elm_parse_proto(txt);
        if (p) s->proto = (uint8_t)p;
        break;
    }
    case S_T20: case S_T40: case S_T60: case S_T80: case S_TA0: case S_TC0:
        if (!take_table(s, txt, (uint8_t)((s->step - S_T20 + 1) * 0x20))) {
            init_next(s, S_END, now);   // 这张表没回答：后面的也不问了
            return;
        }
        break;
    case S_VER:
        if (k == ELM_R_DATA && take_table(s, txt, 0x00)) {   // 锁定后的 0100 只有发动机电脑的
            s->locked = true;
            init_next(s, S_T20, now);
            return;
        }
        init_next(s, S_AR, now);   // 锁了反而不回：发动机电脑不在 7E8，撤回
        return;
    default:
        break;
    }
    init_next(s, s->step + 1, now);
}

static void init_timeout(obd_sess_t *s, int64_t now)
{
    switch (s->step) {
    case S_0100:
        enter_noecu(s, now);
        return;
    case S_T20: case S_T40: case S_T60: case S_T80: case S_TA0: case S_TC0:
        init_next(s, S_END, now);
        return;
    case S_VER:
        init_next(s, S_AR, now);
        return;
    default:
        if (!s->retry) {   // AT 命令超时：清缓冲重发一次，再不行跳过
            s->retry = 1;
            s->flush_rx = true;
            resend(s, now);
            return;
        }
        s->flush_rx = true;
        init_next(s, s->step + 1, now);
    }
}

// ---------- 轮询 ----------

static void task_cmd(const obd_sess_t *s, int k, char *c, size_t n)
{
    const char *cnt = s->locked ? "1" : "";   // 只问一个电脑时告诉适配器回 1 包就返回，不等超时
    if (k == OT_FAST && !s->split && elm_proto_can(s->proto) && sup(s, 0x0C) && sup(s, 0x0D))
        snprintf(c, n, "010C0D%s", cnt);
    else if (k == OT_FAST)
        snprintf(c, n, "01%02X%s", sup(s, 0x0C) ? 0x0C : 0x0D, cnt);
    else if (k == OT_VOLT && s->atrv_ok)
        snprintf(c, n, "ATRV");
    else
        snprintf(c, n, "01%02X%s", TASK_DEF[k].pid, cnt);
}

static bool merged(const obd_sess_t *s)
{
    return !s->split && elm_proto_can(s->proto) && sup(s, 0x0C) && sup(s, 0x0D);
}

static void enter_live(obd_sess_t *s, int64_t now)
{
    s->phase = OBD_PH_LIVE;
    s->inflight = false;
    s->fail_run = s->tmo_run = s->garble_run = 0;
    s->ecu_ms = now;
    for (int k = 0; k < OT_N; k++) {
        obd_task_t *t = &s->t[k];
        memset(t, 0, sizeof *t);
        t->period_ms = TASK_DEF[k].period;
        t->due = now;
        t->on = sup(s, TASK_DEF[k].pid);
    }
    s->t[OT_FAST].on = sup(s, 0x0C) || sup(s, 0x0D);
    s->t[OT_SPD].on = sup(s, 0x0C) && sup(s, 0x0D) && !merged(s);
    s->t[OT_VOLT].on = s->atrv_ok || sup(s, 0x42);
    if (s->v.fuel_type) s->t[OT_FTYPE].on = false;   // 熄火后恢复：读过就不再读
    s->v.rpm_pid = sup(s, 0x0C) ? 1 : -1;
    s->vseq++;
}

static void task_done(obd_sess_t *s, obd_task_t *t, int64_t now, bool ok)
{
    s->inflight = false;
    s->retry = 0;
    if (ok) {
        s->fail_run = s->tmo_run = s->garble_run = 0;
        t->ok_ms = now;
        t->nodata = 0;
        t->due = s->sent_ms + t->period_ms;   // 按发出时间排，保持节奏
    } else {
        if (s->fail_run < 255) s->fail_run++;
        t->due = now + t->period_ms;
    }
}

// 存一个值，返回它是不是这条任务要的
static bool take_val(obd_sess_t *s, const elm_val_t *v, int64_t now)
{
    const uint8_t *d = v->d;
    switch (v->pid) {
    case 0x0C: s->v.has_rpm = true; s->v.rpm = elm_rpm(d); break;
    case 0x0D: s->v.has_kmh = true; s->v.kmh = elm_kmh(d); s->v.kmh_ms = now; break;
    case 0x05: s->v.has_cool = true; s->v.cool_c = elm_temp(d); break;
    case 0x0F: s->v.has_iat = true; s->v.iat_c = elm_temp(d); break;
    case 0x2F: s->v.has_fuel = true; s->v.fuel_pct = elm_pct(d); break;
    case 0x11: s->v.has_thr = true; s->v.thr_pct = elm_pct(d); break;
    case 0x46: s->v.has_amb = true; s->v.amb_c = elm_temp(d); break;
    case 0x42: s->v.has_volt = true; s->v.volt = elm_ecu_volt(d); break;
    case 0x51: s->v.fuel_type = d[0]; break;
    case 0xA4: s->v.gear = elm_gear_a4(d); break;
    case 0xA6: s->v.has_odo = true; s->v.odo_km = elm_odo_km(d); break;
    case 0x04: s->v.has_load = true; s->v.load_pct = elm_pct(d); break;
    case 0x10: s->v.has_maf = true; s->v.maf_gps = elm_maf(d); break;
    default: return false;
    }
    s->vseq++;
    return true;
}

static void live_frame(obd_sess_t *s, const char *txt, elm_kind_t k, int64_t now)
{
    obd_task_t *t = &s->t[s->task];
    if (k == ELM_R_BANNER) {   // 适配器重启过，设置全丢了
        restart_init(s, now);
        return;
    }
    bool atrv = s->task == OT_VOLT && s->atrv_ok;
    if (atrv) {
        float v;
        if (elm_parse_volt(txt, &v)) {
            s->v.has_volt = true;
            s->v.volt = v;
            s->vseq++;
            uint8_t fr = s->fail_run;
            task_done(s, t, now, true);
            s->fail_run = fr;   // ATRV 不问车，不能证明车在回答
            return;
        }
        if (k == ELM_R_DATA) return;   // 迟到的 01 回包：接着等
        if (k == ELM_R_UNKNOWN) {      // 不认 ATRV：改问 0142，车也不支持就不问了
            s->atrv_ok = false;
            t->on = sup(s, 0x42);
        }
        task_done(s, t, now, false);
        return;
    }
    if (k == ELM_R_DATA) {
        elm_val_t v[8];
        int n = elm_parse_01(txt, v, 8);
        uint8_t want = s->task == OT_FAST ? (sup(s, 0x0C) ? 0x0C : 0x0D) : TASK_DEF[s->task].pid;
        bool hit = false, got_spd = false;
        for (int i = 0; i < n; i++) {
            if (v[i].pid == want || (s->task == OT_FAST && merged(s) && v[i].pid == 0x0D)) hit = true;
            if (v[i].pid == 0x0D) got_spd = true;
        }
        if (!hit) return;   // 不是这条的回答（超时后迟到的上一条）：丢掉，接着等
        for (int i = 0; i < n; i++) take_val(s, &v[i], now);
        s->ecu_ms = now;
        if (s->task == OT_FAST && merged(s)) {
            s->merge_bad = got_spd ? 0 : s->merge_bad + 1;
            if (s->merge_bad >= 3) {   // 车只答了第一个：分开问
                s->split = true;
                s->t[OT_SPD].on = true;
                s->t[OT_SPD].due = now;
            }
        }
        if (s->task == OT_FTYPE) t->on = false;   // 燃料类型读一次
        task_done(s, t, now, true);
        return;
    }
    if (k == ELM_R_UNKNOWN && !s->retry) {   // 命令被打断：重发一次
        s->retry = 1;
        resend(s, now);
        return;
    }
    if (k == ELM_R_GARBLE && ++s->garble_run >= 3) {
        restart_init(s, now);
        return;
    }
    // 上次 NO DATA 之后别的 PID 答过：这条是真的不支持，不是熄火。熄火时谁都不答，计数停在 1
    bool counted = false;
    if (k == ELM_R_NODATA || k == ELM_R_UNKNOWN) {
        if (s->ecu_ms > t->nd_ms && now - s->ecu_ms < OBD_OFF_QUIET_MS) counted = ++t->nodata >= 3;
        t->nd_ms = now;
    }
    if (counted) {
        if (s->task == OT_FAST && merged(s)) {   // 合并请求不认：分开问
            s->split = true;
            s->t[OT_SPD].on = true;
            t->nodata = 0;
        } else {
            t->on = false;
            if (s->task == OT_FAST && sup(s, 0x0C)) s->v.rpm_pid = -1;
            if (s->task == OT_GEAR) s->v.gear = 0;
            s->vseq++;
        }
    }
    task_done(s, t, now, false);
}

static void live_pick(obd_sess_t *s, int64_t now)
{
    int best = -1;
    for (int k = 0; k < OT_N; k++) {
        obd_task_t *t = &s->t[k];
        if (!t->on || t->due > now) continue;
        if (best < 0 || t->due < s->t[best].due) best = k;   // 最过期的先发
    }
    if (best < 0) return;
    char c[24];
    task_cmd(s, best, c, sizeof c);
    s->task = best;
    s->retry = 0;
    send_cmd(s, K_POLL, c, OBD_TMO_POLL_MS, now);
}

// ---------- 熄火 ----------

static void enter_noecu(obd_sess_t *s, int64_t now)
{
    s->phase = OBD_PH_NOECU;
    s->inflight = false;
    s->noecu_ms = now;
    s->next_ms = now + OBD_PROBE_MS;
    s->want_drop = false;
    clear_vals(s, true);
}

static void noecu_frame(obd_sess_t *s, const char *txt, elm_kind_t k, int64_t now)
{
    if (k == ELM_R_BANNER) {
        restart_init(s, now);
        return;
    }
    if (s->kind == K_PROBE_RV) {
        float v;
        if (elm_parse_volt(txt, &v)) {
            s->v.has_volt = true;
            s->v.volt = v;
            s->vseq++;
        }
        send_cmd(s, K_PROBE, "0100", OBD_TMO_SEARCH_SAVED_MS, now);
        return;
    }
    if (k == ELM_R_DATA && take_table(s, txt, 0x00)) {   // 车上电了
        s->bm_ok = true;
        s->ecu_ms = now;
        s->inflight = false;
        if (s->tables_done) enter_live(s, now);
        else {
            s->phase = OBD_PH_INIT;
            s->init_ms = now;
            init_next(s, S_DPN, now);
        }
        return;
    }
    s->inflight = false;
    s->next_ms = now + OBD_PROBE_MS;
}

static void noecu_tick(obd_sess_t *s, int64_t now)
{
    if (s->inflight) {
        if (now - s->sent_ms > s->tmo_ms) {
            s->inflight = false;
            s->flush_rx = true;
            s->next_ms = now + OBD_PROBE_MS;
        }
        return;
    }
    // 熄火够久、发电机也没转：请调用方断开，让适配器睡（obd-adapter.md 7.5）
    if (now - s->noecu_ms >= (s->drop_after_ms ? s->drop_after_ms : OBD_DROP_AFTER_MS) && (!s->v.has_volt || s->v.volt < OBD_DROP_VOLT)) {
        s->want_drop = true;
        return;
    }
    if (now >= s->next_ms) {
        if (s->atrv_ok) send_cmd(s, K_PROBE_RV, "ATRV", OBD_TMO_AT_MS, now);
        else send_cmd(s, K_PROBE, "0100", OBD_TMO_SEARCH_SAVED_MS, now);
    }
}

// ---------- 对外 ----------

void obd_sess_start(obd_sess_t *s, int64_t now)
{
    void (*send)(const char *, void *) = s->send;
    void *ctx = s->ctx;
    uint8_t saved = s->saved_proto;
    uint32_t drop = s->drop_after_ms;
    obd_vals_t keep = s->v;
    memset(s, 0, sizeof *s);
    s->send = send;
    s->ctx = ctx;
    s->saved_proto = saved;
    s->drop_after_ms = drop;
    s->v.fuel_type = keep.fuel_type;   // 同一台车，断线重连不用再读
    restart_init(s, now);
}

void obd_sess_stop(obd_sess_t *s)
{
    s->phase = OBD_PH_IDLE;
    s->inflight = false;
    clear_vals(s, false);
}

void obd_sess_frame(obd_sess_t *s, const char *txt, int64_t now)
{
    if (s->phase == OBD_PH_IDLE) return;
    elm_kind_t k = elm_classify(txt);
    if (!s->inflight) {   // 没人问却来了一帧：只认「适配器重启」
        if (k == ELM_R_BANNER) restart_init(s, now);
        return;
    }
    if (k == ELM_R_EMPTY) return;   // 只有 SEARCHING... 之类：接着等
    if (s->phase == OBD_PH_INIT) init_frame(s, txt, k, now);
    else if (s->phase == OBD_PH_LIVE) live_frame(s, txt, k, now);
    else noecu_frame(s, txt, k, now);
}

void obd_sess_tick(obd_sess_t *s, int64_t now)
{
    switch (s->phase) {
    case OBD_PH_INIT:
        if (now - s->init_ms > INIT_STALL_MS) s->want_reconnect = true;
        if (s->inflight && now - s->sent_ms > s->tmo_ms) init_timeout(s, now);
        break;
    case OBD_PH_LIVE:
        // 熄火：连续失败，而且好几秒没有新值
        if (s->fail_run >= OBD_OFF_FAILS && now - s->ecu_ms >= OBD_OFF_QUIET_MS) {
            enter_noecu(s, now);
            break;
        }
        if (s->inflight && now - s->sent_ms > s->tmo_ms) {
            s->flush_rx = true;
            if (++s->tmo_run >= 4) {   // 一连 4 次超时：适配器可能卡了，从头来
                restart_init(s, now);
                break;
            }
            if (!s->retry) {
                s->retry = 1;
                resend(s, now);
                break;
            }
            task_done(s, &s->t[s->task], now, false);
        }
        if (!s->inflight) live_pick(s, now);
        break;
    case OBD_PH_NOECU:
        noecu_tick(s, now);
        break;
    default:
        break;
    }
}

void obd_sess_vals(const obd_sess_t *s, int64_t now, obd_vals_t *out)
{
    *out = s->v;
    if (s->phase != OBD_PH_LIVE) {
        bool hv = out->has_volt;
        float v = out->volt;
        int8_t rp = out->rpm_pid;
        uint8_t ft = out->fuel_type;
        memset(out, 0, sizeof *out);
        out->rpm_pid = rp;
        out->fuel_type = ft;
        if (s->phase == OBD_PH_NOECU) {   // 熄火时电压照样有（ATRV 量的是 OBD 口）
            out->has_volt = hv;
            out->volt = v;
        }
        return;
    }
#define STALE(k) (!s->t[k].on || now - s->t[k].ok_ms > (s->t[k].period_ms * 3 > 3000 ? s->t[k].period_ms * 3 : 3000))
    bool spd_sep = s->t[OT_SPD].on;
    if (STALE(OT_FAST)) out->has_rpm = false;
    if (spd_sep ? STALE(OT_SPD) : STALE(OT_FAST)) out->has_kmh = false;
    if (!sup(s, 0x0C)) out->has_rpm = false;
    if (STALE(OT_THR)) out->has_thr = false;
    if (STALE(OT_GEAR)) out->gear = 0;
    if (STALE(OT_COOL)) out->has_cool = false;
    if (STALE(OT_IAT)) out->has_iat = false;
    if (STALE(OT_VOLT)) out->has_volt = false;
    if (STALE(OT_FUEL)) out->has_fuel = false;
    if (STALE(OT_AMB)) out->has_amb = false;
    if (STALE(OT_ODO)) out->has_odo = false;
    if (STALE(OT_LOAD)) out->has_load = false;
    if (STALE(OT_MAF)) out->has_maf = false;
#undef STALE
}
