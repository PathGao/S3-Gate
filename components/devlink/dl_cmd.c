#include "dl_cmd.h"
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"

static int hexv(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

// 取字符串字段到 dst（cap 含结尾 0）。缺字段返回 "missing"，太长返回 "too long"
static const char *str(const cJSON *o, const char *key, char *dst, size_t cap, bool required)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (!v) {
        dst[0] = 0;
        return required ? "missing" : NULL;
    }
    if (!cJSON_IsString(v) || !v->valuestring) return "type";
    size_t n = strlen(v->valuestring);
    if (n >= cap) return "too long";
    memcpy(dst, v->valuestring, n + 1);
    return NULL;
}

// 64 位十六进制字段 → 32 字节。缺、类型不对、长度不对、有非十六进制字符都返回 false
static bool hex32(const cJSON *o, const char *key, uint8_t out[32])
{
    char hex[65];
    if (str(o, key, hex, sizeof hex, true) || strlen(hex) != 64) return false;
    for (int i = 0; i < 32; i++) {
        int hi = hexv(hex[2 * i]), lo = hexv(hex[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = (uint8_t)(hi << 4 | lo);
    }
    return true;
}

// 非负整数：JSON 数字或全数字的字符串都收（sid 两种写法都可能）
static bool uint_of(const cJSON *v, uint32_t *out)
{
    if (cJSON_IsNumber(v)) {
        double d = v->valuedouble;
        if (d < 0 || d > 4294967295.0 || d != (double)(uint32_t)d) return false;
        *out = (uint32_t)d;
        return true;
    }
    if (cJSON_IsString(v) && v->valuestring && v->valuestring[0]) {
        char *end;
        unsigned long long x = strtoull(v->valuestring, &end, 10);
        if (*end || x > 0xFFFFFFFFull || v->valuestring[0] == '-') return false;
        *out = (uint32_t)x;
        return true;
    }
    return false;
}

static const char *parse(const cJSON *o, dl_cmd_t *c)
{
    if (!cJSON_IsObject(o)) return "json";
    const cJSON *op = cJSON_GetObjectItemCaseSensitive(o, "op");
    if (!cJSON_IsString(op) || !op->valuestring) return "op";
    strncpy(c->opname, op->valuestring, sizeof c->opname - 1);
    // opname 要原样塞回 ack/reject 的 JSON：只留字母数字和下划线，别的换成 _，免得引号、反斜杠把 JSON 弄坏
    for (char *p = c->opname; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '_')) *p = '_';
    const char *s, *e;
    s = c->opname;
    if (!strcmp(s, "mark")) c->op = DL_CMD_MARK;
    else if (!strcmp(s, "reboot")) c->op = DL_CMD_REBOOT;
    else if (!strcmp(s, "ota_cancel")) c->op = DL_CMD_OTA_CANCEL;
    else if (!strcmp(s, "cd_ack")) c->op = DL_CMD_CD_ACK;
    else if (!strcmp(s, "snap")) c->op = DL_CMD_SNAP;
    else if (!strcmp(s, "logs")) {
        const cJSON *lv = cJSON_GetObjectItemCaseSensitive(o, "level");
        uint32_t l;
        if (!lv || !uint_of(lv, &l) || l > 5) return "level";
        c->level = (int)l;
        if ((e = str(o, "tag", c->tag, sizeof c->tag, false))) return e;
        c->op = DL_CMD_LOGS;
    } else if (!strcmp(s, "wifi")) {
        if ((e = str(o, "ssid", c->ssid, sizeof c->ssid, true))) return e;
        if (!c->ssid[0]) return "ssid";
        if ((e = str(o, "pass", c->pass, sizeof c->pass, false))) return e;
        c->op = DL_CMD_WIFI;
    } else if (!strcmp(s, "e2e_ack")) {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, "sid");
        if (!v || !uint_of(v, &c->sid)) return "sid";
        c->op = DL_CMD_E2E_ACK;
    } else if (!strcmp(s, "ota")) {
        if ((e = str(o, "url", c->url, sizeof c->url, true))) return e;
        // 只收 http://：协议约定固件走 VPS 的 HTTP 目录、完整性靠 sha256（docs/devlink.md 第 4 节），固件里没配 CA 证书
        if (strncmp(c->url, "http://", 7) != 0) return "url";
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, "size");
        if (!v || !uint_of(v, &c->size) || c->size == 0) return "size";
        v = cJSON_GetObjectItemCaseSensitive(o, "sid");
        if (!v || !uint_of(v, &c->sid)) return "sid";
        if (!hex32(o, "sha256", c->sha256)) return "sha256";
        if (!hex32(o, "sig", c->sig)) return "sig";   // 签名对不对由调用方用密钥核（dl_sig.c）
        c->op = DL_CMD_OTA;
    } else {
        return "unknown op";
    }
    return NULL;
}

const char *dl_cmd_parse(const char *json, size_t n, dl_cmd_t *c)
{
    memset(c, 0, sizeof *c);
    cJSON *o = cJSON_ParseWithLength(json, n);
    if (!o) return "json";
    const char *e = parse(o, c);
    cJSON_Delete(o);
    if (e) c->op = DL_CMD_BAD;
    return e;
}
