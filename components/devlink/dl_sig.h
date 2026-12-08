#pragma once
// ota 命令的授权：sig = HMAC-SHA256(key, "<sid>|<size>|<sha256 小写十六进制>|<url>")（docs/devlink.md 第 2 节）。
// key 32 字节，构建时从仓库外的文件读进 build 目录的 dl_ota_key.h（CMakeLists.txt），不进 git。
// 纯逻辑（mbedtls md），主机上测 test/test_dl_sig.c。
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "dl_cmd.h"

#define DL_OTA_KEY_LEN 32

// 拼被签的串，返回长度（不含结尾 0）；放不下返回 0
size_t dl_ota_sig_msg(const dl_cmd_t *c, char *buf, size_t cap);
// c->sig 是不是 key 对这条命令的签名。比较不随第一个不同字节提前结束
bool dl_ota_sig_ok(const uint8_t key[DL_OTA_KEY_LEN], const dl_cmd_t *c);
