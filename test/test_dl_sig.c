// ota 命令的签名校验（docs/devlink.md 第 2 节）。HMAC 用 IDF 自带的 mbedtls，期望值用 Python hmac 独立算的：
//   python3 -c "import hmac,hashlib;print(hmac.new(bytes(range(32)),b'7|123456|0011…eeff|http://h/fw.bin',hashlib.sha256).hexdigest())"
// J=$IDF_PATH/components/json/cJSON  M=$IDF_PATH/components/mbedtls/mbedtls
// cc -I components/devlink -I test -I $J -I $M/include -DMBEDTLS_CONFIG_FILE='"dl_mbedtls_host.h"' test/test_dl_sig.c
//    components/devlink/dl_sig.c components/devlink/dl_cmd.c $J/cJSON.c $M/library/md.c $M/library/sha256.c
//    $M/library/platform_util.c -lm -o /tmp/test_dl_sig && /tmp/test_dl_sig
#include <string.h>
#include "check.h"
#include "dl_cmd.h"
#include "dl_sig.h"

static const uint8_t KEY[32] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15,
                                16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31};
#define SHA "00112233445566778899aabbccddeeff00112233445566778899AABBCCDDEEFF"
#define SIG7 "4b41cf4c9b72edbcdece1268c87b6fb537728df1a346aa7db8f2461acbe89736"    // sid 7、size 123456
#define SIG42 "9c06a246e85b7b420bfa1342e52e40fdd3a0278e68dcd778a7e7ea7d379e3072"   // sid 42、size 1

static bool ok(const char *json, const uint8_t *key)
{
    dl_cmd_t c;
    if (dl_cmd_parse(json, strlen(json), &c)) return false;
    return dl_ota_sig_ok(key, &c);
}

static void test_msg(void)
{
    dl_cmd_t c;
    const char *j = "{\"op\":\"ota\",\"url\":\"http://h/fw.bin\",\"size\":123456,\"sha256\":\"" SHA "\",\"sid\":\"7\",\"sig\":\"" SIG7 "\"}";
    CHECK(dl_cmd_parse(j, strlen(j), &c) == NULL);
    char m[400];
    size_t n = dl_ota_sig_msg(&c, m, sizeof m);
    // sha256 一律按小写拼（命令里写大写也一样），sid 按十进制数字拼（命令里写成字符串也一样）
    CHECK(n == strlen("7|123456|00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff|http://h/fw.bin"));
    CHECK(strcmp(m, "7|123456|00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff|http://h/fw.bin") == 0);
    CHECK(dl_ota_sig_msg(&c, m, 20) == 0);   // 放不下
}

static void test_good(void)
{
    CHECK(ok("{\"op\":\"ota\",\"url\":\"http://h/fw.bin\",\"size\":123456,\"sha256\":\"" SHA "\",\"sid\":7,\"sig\":\"" SIG7 "\"}", KEY));
    CHECK(ok("{\"op\":\"ota\",\"url\":\"http://h/fw.bin\",\"size\":1,\"sha256\":\"" SHA "\",\"sid\":\"42\",\"sig\":\"" SIG42 "\"}", KEY));
}

static void test_wrong_key(void)
{
    uint8_t k2[32];
    memcpy(k2, KEY, 32);
    k2[31] ^= 1;
    CHECK(!ok("{\"op\":\"ota\",\"url\":\"http://h/fw.bin\",\"size\":123456,\"sha256\":\"" SHA "\",\"sid\":7,\"sig\":\"" SIG7 "\"}", k2));
}

// 签名对，但改了被签的任一字段
static void test_tampered(void)
{
    CHECK(!ok("{\"op\":\"ota\",\"url\":\"http://h/fw.bin\",\"size\":123456,\"sha256\":\"" SHA "\",\"sid\":8,\"sig\":\"" SIG7 "\"}", KEY));
    CHECK(!ok("{\"op\":\"ota\",\"url\":\"http://h/fw.bin\",\"size\":123457,\"sha256\":\"" SHA "\",\"sid\":7,\"sig\":\"" SIG7 "\"}", KEY));
    CHECK(!ok("{\"op\":\"ota\",\"url\":\"http://h/fw.bin\",\"size\":123456,\"sha256\":\"10112233445566778899aabbccddeeff00112233445566778899AABBCCDDEEFF\",\"sid\":7,\"sig\":\"" SIG7 "\"}", KEY));
    CHECK(!ok("{\"op\":\"ota\",\"url\":\"http://evil/fw.bin\",\"size\":123456,\"sha256\":\"" SHA "\",\"sid\":7,\"sig\":\"" SIG7 "\"}", KEY));
    // 签名本身改一位
    CHECK(!ok("{\"op\":\"ota\",\"url\":\"http://h/fw.bin\",\"size\":123456,\"sha256\":\"" SHA "\",\"sid\":7,\"sig\":\"4b41cf4c9b72edbcdece1268c87b6fb537728df1a346aa7db8f2461acbe89737\"}", KEY));
}

static void test_missing(void)
{
    dl_cmd_t c;
    const char *j = "{\"op\":\"ota\",\"url\":\"http://h/fw.bin\",\"size\":123456,\"sha256\":\"" SHA "\",\"sid\":7}";
    const char *e = dl_cmd_parse(j, strlen(j), &c);
    CHECK(e && strcmp(e, "sig") == 0);
    CHECK(!dl_ota_sig_ok(KEY, &c));   // 解析失败的命令（sig 全 0）也不会被误放行
}

int main(void)
{
    RUN(test_msg);
    RUN(test_good);
    RUN(test_wrong_key);
    RUN(test_tampered);
    RUN(test_missing);
    return DONE();
}
