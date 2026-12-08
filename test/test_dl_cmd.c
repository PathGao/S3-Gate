// J=$IDF_PATH/components/json/cJSON（tools/idf.sh 用的那份 IDF）
// cc -I components/devlink -I $J test/test_dl_cmd.c components/devlink/dl_cmd.c $J/cJSON.c -lm -o /tmp/test_dl_cmd && /tmp/test_dl_cmd
#include <string.h>
#include "check.h"
#include "dl_cmd.h"

static const char *P(const char *s, dl_cmd_t *c) { return dl_cmd_parse(s, strlen(s), c); }
#define SHA "00112233445566778899aabbccddeeff00112233445566778899AABBCCDDEEFF"
#define SIG ",\"sig\":\"4b41cf4c9b72edbcdece1268c87b6fb537728df1a346aa7db8f2461acbe89736\""

static void test_simple_ops(void)
{
    dl_cmd_t c;
    CHECK(P("{\"op\":\"mark\"}", &c) == NULL);
    CHECK_EQ(c.op, DL_CMD_MARK);
    CHECK(P("{\"op\":\"reboot\"}", &c) == NULL);
    CHECK_EQ(c.op, DL_CMD_REBOOT);
    CHECK(P("{\"op\":\"snap\"}", &c) == NULL);
    CHECK_EQ(c.op, DL_CMD_SNAP);
    CHECK(P("{\"op\":\"ota_cancel\"}", &c) == NULL);
    CHECK_EQ(c.op, DL_CMD_OTA_CANCEL);
    CHECK(P("{\"op\":\"cd_ack\"}", &c) == NULL);
    CHECK_EQ(c.op, DL_CMD_CD_ACK);
    CHECK(strcmp(c.opname, "cd_ack") == 0);
}

static void test_logs(void)
{
    dl_cmd_t c;
    CHECK(P("{\"op\":\"logs\",\"level\":4,\"tag\":\"ble\"}", &c) == NULL);
    CHECK_EQ(c.op, DL_CMD_LOGS);
    CHECK_EQ(c.level, 4);
    CHECK(strcmp(c.tag, "ble") == 0);
    CHECK(P("{\"op\":\"logs\",\"level\":0}", &c) == NULL);
    CHECK_EQ(c.tag[0], 0);
    CHECK(P("{\"op\":\"logs\",\"level\":6}", &c) != NULL);
    CHECK(P("{\"op\":\"logs\",\"level\":-1}", &c) != NULL);
    CHECK(P("{\"op\":\"logs\",\"level\":2.5}", &c) != NULL);
    CHECK(P("{\"op\":\"logs\"}", &c) != NULL);
    CHECK_EQ(c.op, DL_CMD_BAD);
    CHECK(strcmp(c.opname, "logs") == 0);   // 拒绝时也知道是哪条命令
}

static void test_wifi(void)
{
    dl_cmd_t c;
    CHECK(P("{\"op\":\"wifi\",\"ssid\":\"Pixel\",\"pass\":\"12345678\"}", &c) == NULL);
    CHECK(strcmp(c.ssid, "Pixel") == 0 && strcmp(c.pass, "12345678") == 0);
    CHECK(P("{\"op\":\"wifi\",\"ssid\":\"\"}", &c) != NULL);
    CHECK(P("{\"op\":\"wifi\",\"ssid\":\"0123456789012345678901234567890123\"}", &c) != NULL);   // 33 字节
    CHECK(P("{\"op\":\"wifi\",\"ssid\":5}", &c) != NULL);
}

static void test_ota(void)
{
    dl_cmd_t c;
    CHECK(P("{\"op\":\"ota\",\"url\":\"http://h/fw.bin\",\"size\":123456,\"sha256\":\"" SHA "\",\"sid\":7" SIG "}", &c) == NULL);
    CHECK_EQ(c.op, DL_CMD_OTA);
    CHECK_EQ(c.size, 123456);
    CHECK_EQ(c.sid, 7);
    CHECK_EQ(c.sha256[0], 0x00);
    CHECK_EQ(c.sha256[1], 0x11);
    CHECK_EQ(c.sha256[31], 0xFF);
    CHECK(P("{\"op\":\"ota\",\"url\":\"http://h/fw.bin\",\"size\":1,\"sha256\":\"" SHA "\",\"sid\":\"42\"" SIG "}", &c) == NULL);
    CHECK_EQ(c.sid, 42);   // sid 写成字符串也收
    const char *e = P("{\"op\":\"ota\",\"url\":\"ftp://h\",\"size\":1,\"sha256\":\"" SHA "\",\"sid\":1" SIG "}", &c);
    CHECK(e && strcmp(e, "url") == 0);
    e = P("{\"op\":\"ota\",\"url\":\"https://h\",\"size\":1,\"sha256\":\"" SHA "\",\"sid\":1" SIG "}", &c);
    CHECK(e && strcmp(e, "url") == 0);   // 没配证书，https 不收
    e = P("{\"op\":\"ota\",\"url\":\"http://h\",\"size\":0,\"sha256\":\"" SHA "\",\"sid\":1" SIG "}", &c);
    CHECK(e && strcmp(e, "size") == 0);
    e = P("{\"op\":\"ota\",\"url\":\"http://h\",\"size\":1,\"sha256\":\"00zz\",\"sid\":1" SIG "}", &c);
    CHECK(e && strcmp(e, "sha256") == 0);
    e = P("{\"op\":\"ota\",\"url\":\"http://h\",\"size\":1,\"sha256\":\"" SHA "00\",\"sid\":1" SIG "}", &c);
    CHECK(e != NULL);   // 66 位（取字段时就超长了）
    e = P("{\"op\":\"ota\",\"url\":\"http://h\",\"size\":1,\"sha256\":\"" SHA "\",\"sid\":\"42x\"" SIG "}", &c);
    CHECK(e && strcmp(e, "sid") == 0);
    e = P("{\"op\":\"ota\",\"url\":\"http://h\",\"size\":1,\"sha256\":\"" SHA "\"" SIG "}", &c);
    CHECK(e && strcmp(e, "sid") == 0);
    e = P("{\"op\":\"ota\",\"url\":\"http://h\",\"size\":1,\"sha256\":\"g0112233445566778899aabbccddeeff00112233445566778899AABBCCDDEEFF\",\"sid\":1" SIG "}", &c);
    CHECK(e && strcmp(e, "sha256") == 0);
}

// sig：HMAC-SHA256 的 64 位十六进制，必填（docs/devlink.md 第 2 节）。这里只管语法，对不对在 test_dl_sig.c
static void test_ota_sig(void)
{
    dl_cmd_t c;
    CHECK(P("{\"op\":\"ota\",\"url\":\"http://h/fw.bin\",\"size\":123456,\"sha256\":\"" SHA "\",\"sid\":7" SIG "}", &c) == NULL);
    CHECK_EQ(c.sig[0], 0x4b);
    CHECK_EQ(c.sig[31], 0x36);
    const char *e = P("{\"op\":\"ota\",\"url\":\"http://h/fw.bin\",\"size\":1,\"sha256\":\"" SHA "\",\"sid\":7}", &c);
    CHECK(e && strcmp(e, "sig") == 0);   // 缺 sig
    CHECK_EQ(c.op, DL_CMD_BAD);
    e = P("{\"op\":\"ota\",\"url\":\"http://h/fw.bin\",\"size\":1,\"sha256\":\"" SHA "\",\"sid\":7,\"sig\":\"4b41\"}", &c);
    CHECK(e && strcmp(e, "sig") == 0);   // 太短
    e = P("{\"op\":\"ota\",\"url\":\"http://h/fw.bin\",\"size\":1,\"sha256\":\"" SHA "\",\"sid\":7,"
          "\"sig\":\"zz41cf4c9b72edbcdece1268c87b6fb537728df1a346aa7db8f2461acbe89736\"}", &c);
    CHECK(e && strcmp(e, "sig") == 0);   // 不是十六进制
    e = P("{\"op\":\"ota\",\"url\":\"http://h/fw.bin\",\"size\":1,\"sha256\":\"" SHA "\",\"sid\":7,\"sig\":5}", &c);
    CHECK(e && strcmp(e, "sig") == 0);   // 类型不对
}

static void test_bad(void)
{
    dl_cmd_t c;
    CHECK(P("", &c) != NULL);
    CHECK(P("{", &c) != NULL);
    CHECK(P("[1]", &c) != NULL);
    CHECK(P("{\"op\":3}", &c) != NULL);
    const char *e = P("{\"op\":\"selfdestruct\"}", &c);
    CHECK(e && strcmp(e, "unknown op") == 0);
    CHECK(strcmp(c.opname, "selfdestruct") == 0);
    P("{\"op\":\"a\\\"b\\\\c\"}", &c);   // op 里有引号和反斜杠：回 reject 时不能弄坏 JSON
    CHECK(strcmp(c.opname, "a_b_c") == 0);
    // 不要求 0 结尾：只看前 n 字节
    const char *s = "{\"op\":\"mark\"}garbage";
    CHECK(dl_cmd_parse(s, 13, &c) == NULL);
}

// 新固件自检的端到端确认：只要 sid（数字或全数字字符串）
static void test_e2e_ack(void)
{
    dl_cmd_t c;
    CHECK(P("{\"op\":\"e2e_ack\",\"sid\":7}", &c) == NULL);
    CHECK_EQ(c.op, DL_CMD_E2E_ACK);
    CHECK_EQ(c.sid, 7);
    CHECK(P("{\"op\":\"e2e_ack\",\"sid\":\"0\"}", &c) == NULL);
    CHECK_EQ(c.sid, 0);
    const char *e = P("{\"op\":\"e2e_ack\"}", &c);
    CHECK(e && strcmp(e, "sid") == 0);
    CHECK_EQ(c.op, DL_CMD_BAD);
    CHECK(strcmp(c.opname, "e2e_ack") == 0);
    e = P("{\"op\":\"e2e_ack\",\"sid\":-1}", &c);
    CHECK(e && strcmp(e, "sid") == 0);
}

int main(void)
{
    RUN(test_simple_ops);
    RUN(test_logs);
    RUN(test_wifi);
    RUN(test_ota);
    RUN(test_ota_sig);
    RUN(test_e2e_ack);
    RUN(test_bad);
    return DONE();
}
