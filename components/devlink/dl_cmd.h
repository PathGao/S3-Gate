#pragma once
// 下行命令 #DL,<json> 的解析（docs/devlink.md 第 2 节）。只做语法和取值检查，不执行。
// 纯逻辑（用 IDF 自带的 cJSON），主机上测 test/test_dl_cmd.c。
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    DL_CMD_BAD,
    DL_CMD_MARK,
    DL_CMD_LOGS,
    DL_CMD_REBOOT,
    DL_CMD_WIFI,
    DL_CMD_OTA,
    DL_CMD_OTA_CANCEL,
    DL_CMD_CD_ACK,
    DL_CMD_E2E_ACK,    // Mac 回的端到端确认（新固件自检用，dl_valid.h），带 sid
    DL_CMD_SNAP,       // 截一张屏上传（不打标记）
} dl_cmd_op_t;

typedef struct {
    dl_cmd_op_t op;
    char opname[16];   // 原样的 op（回 ack/reject 用），认不出也尽量填
    int level;         // logs：0–5，同 esp_log_level_t
    char tag[24];      // logs：空 = 全部（"*"）
    char ssid[33];
    char pass[65];
    char url[200];
    uint32_t size;
    uint8_t sha256[32];
    uint32_t sid;      // ota、e2e_ack
    uint8_t sig[32];   // ota：HMAC-SHA256 签名，校验在 dl_sig.c
} dl_cmd_t;

// 解析 n 字节（不要求 0 结尾）。成功返回 NULL；失败返回原因（静态字符串），c->opname 尽量填好
const char *dl_cmd_parse(const char *json, size_t n, dl_cmd_t *c);
