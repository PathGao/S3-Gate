// ota、boot 事件的 JSON（components/devlink/dl_evfmt.h），带不带 sid
// cc -I components/devlink test/test_dl_evfmt.c components/devlink/dl_evfmt.c -o /tmp/test_dl_evfmt && /tmp/test_dl_evfmt
#include <string.h>
#include "check.h"
#include "dl_evfmt.h"

static void test_ota(void)
{
    char b[224];
    int n = dl_fmt_ota(b, sizeof b, 7, "ready", "");
    CHECK(strcmp(b, "{\"ev\":\"ota\",\"st\":\"ready\",\"sid\":7}") == 0);
    CHECK_EQ(n, (int)strlen(b));
    dl_fmt_ota(b, sizeof b, 4294967295u, "retry", ",\"reason\":\"hotspot\",\"try\":2");
    CHECK(strcmp(b, "{\"ev\":\"ota\",\"st\":\"retry\",\"sid\":4294967295,\"reason\":\"hotspot\",\"try\":2}") == 0);
    CHECK(dl_fmt_ota(b, 20, 7, "ready", "") >= 20);   // 放不下：返回值 ≥ cap，调用方丢掉
}

static void test_boot(void)
{
    char b[224];
    dl_boot_t x = {.reset = "sw", .fw = "0123456789abcdef", .ota_state = "pending_verify", .part = "ota_1"};
    dl_fmt_boot(b, sizeof b, &x);
    CHECK(strcmp(b, "{\"ev\":\"boot\",\"reset\":\"sw\",\"fw\":\"0123456789abcdef\",\"ota_state\":\"pending_verify\",\"part\":\"ota_1\"}") == 0);
    x.has_sid = true;
    x.sid = 12;
    dl_fmt_boot(b, sizeof b, &x);
    CHECK(strcmp(b, "{\"ev\":\"boot\",\"reset\":\"sw\",\"fw\":\"0123456789abcdef\",\"ota_state\":\"pending_verify\",\"part\":\"ota_1\",\"sid\":12}") == 0);
    x.rollback = "no_phone_90s";
    x.ota_state = "valid";
    x.part = "ota_0";
    dl_fmt_boot(b, sizeof b, &x);
    CHECK(strcmp(b, "{\"ev\":\"boot\",\"reset\":\"sw\",\"fw\":\"0123456789abcdef\",\"ota_state\":\"valid\",\"part\":\"ota_0\",\"rollback\":\"no_phone_90s\",\"sid\":12}") == 0);
    x.fw = "0123456789abcdef0123";   // fw 只取前 16 位
    x.has_sid = false;
    x.rollback = NULL;
    dl_fmt_boot(b, sizeof b, &x);
    CHECK(strstr(b, "\"fw\":\"0123456789abcdef\",") != NULL);
    CHECK(strstr(b, "sid") == NULL);
}

int main(void)
{
    RUN(test_ota);
    RUN(test_boot);
    return DONE();
}
