#include "dl_evfmt.h"
#include <stdio.h>

int dl_fmt_ota(char *b, size_t cap, uint32_t sid, const char *st, const char *extra)
{
    return snprintf(b, cap, "{\"ev\":\"ota\",\"st\":\"%s\",\"sid\":%lu%s}", st, (unsigned long)sid, extra);
}

int dl_fmt_boot(char *b, size_t cap, const dl_boot_t *x)
{
    char rb[64] = "", sid[24] = "";
    if (x->rollback) snprintf(rb, sizeof rb, ",\"rollback\":\"%s\"", x->rollback);
    if (x->has_sid) snprintf(sid, sizeof sid, ",\"sid\":%lu", (unsigned long)x->sid);
    return snprintf(b, cap, "{\"ev\":\"boot\",\"reset\":\"%s\",\"fw\":\"%.16s\",\"ota_state\":\"%s\",\"part\":\"%s\"%s%s}",
                    x->reset, x->fw, x->ota_state, x->part, rb, sid);
}
