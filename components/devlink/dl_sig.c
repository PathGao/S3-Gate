#include "dl_sig.h"
#include <stdio.h>
#include "mbedtls/md.h"

size_t dl_ota_sig_msg(const dl_cmd_t *c, char *buf, size_t cap)
{
    char sha[65];
    for (int i = 0; i < 32; i++) snprintf(sha + 2 * i, 3, "%02x", c->sha256[i]);
    int n = snprintf(buf, cap, "%lu|%lu|%s|%s", (unsigned long)c->sid, (unsigned long)c->size, sha, c->url);
    if (n <= 0 || (size_t)n >= cap) return 0;
    return (size_t)n;
}

bool dl_ota_sig_ok(const uint8_t key[DL_OTA_KEY_LEN], const dl_cmd_t *c)
{
    char msg[300];   // url 最长 199 + sid、size 各 10 位 + sha256 64 位 + 3 个竖线
    size_t n = dl_ota_sig_msg(c, msg, sizeof msg);
    if (!n) return false;
    uint8_t mac[32];
    const mbedtls_md_info_t *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!md || mbedtls_md_hmac(md, key, DL_OTA_KEY_LEN, (const unsigned char *)msg, n, mac) != 0) return false;
    // 常数时间：全部 32 字节都比完再看结果，不给按响应时间逐字节猜签名的机会
    volatile uint8_t diff = 0;
    for (int i = 0; i < 32; i++) diff |= mac[i] ^ c->sig[i];
    return diff == 0;
}
