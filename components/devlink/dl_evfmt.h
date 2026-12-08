#pragma once
// 几个要和 OTA 会话对上的事件的 JSON（docs/devlink.md 第 1 节 EVENT）。纯格式化，主机上测 test/test_dl_evfmt.c。
// 返回值同 snprintf：≥ cap 表示放不下（调用方丢掉这条）。
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// {"ev":"ota","st":"<st>","sid":N<extra>}；extra 是拼好的 ,"k":v 片段，没有就传 ""
int dl_fmt_ota(char *b, size_t cap, uint32_t sid, const char *st, const char *extra);

typedef struct {
    const char *reset, *fw, *ota_state, *part;
    const char *rollback;   // NULL = 没被回滚
    bool has_sid;           // OTA 后的第一次开机：带上 NVS 里记的会话号
    uint32_t sid;
} dl_boot_t;

// {"ev":"boot","reset":…,"fw":<前 16 位>,"ota_state":…,"part":…[,"rollback":…][,"sid":N]}
int dl_fmt_boot(char *b, size_t cap, const dl_boot_t *x);
