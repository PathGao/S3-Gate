#!/bin/sh
# devlink 要求的构建配置（components/devlink/dl_cfgcheck.h）：缺回滚或 flash ELF 崩溃转储时必须编译失败。
# 用假的 sdkconfig.h 预处理那个头文件。sh test/test_dl_cfgcheck.sh
set -u
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
fail=0
# $1 = 期望 ok|error，$2.. = sdkconfig.h 里的 #define 行
case_() {
    want=$1
    shift
    : > "$d/sdkconfig.h"
    for l in "$@"; do echo "#define $l 1" >> "$d/sdkconfig.h"; done
    if cc -E -I "$d" components/devlink/dl_cfgcheck.h > /dev/null 2> "$d/err"; then got=ok; else got=error; fi
    if [ "$got" != "$want" ]; then
        echo "FAIL：配置 [$*] 期望 $want，得到 $got"; cat "$d/err"; fail=1
    fi
}
ALL="CONFIG_DEVLINK CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH CONFIG_ESP_COREDUMP_DATA_FORMAT_ELF"
case_ ok $ALL
case_ error CONFIG_DEVLINK CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH CONFIG_ESP_COREDUMP_DATA_FORMAT_ELF
case_ error CONFIG_DEVLINK CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE CONFIG_ESP_COREDUMP_DATA_FORMAT_ELF
case_ error CONFIG_DEVLINK CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
case_ ok   # 关掉 devlink 时什么都不要求
# 报错里要写怎么修
: > "$d/sdkconfig.h"; echo "#define CONFIG_DEVLINK 1" >> "$d/sdkconfig.h"
cc -E -I "$d" components/devlink/dl_cfgcheck.h > /dev/null 2> "$d/err"
grep -q "menuconfig" "$d/err" && grep -q "sdkconfig" "$d/err" || { echo "FAIL：报错里没写修法"; cat "$d/err"; fail=1; }
[ $fail = 0 ] && echo "dl_cfgcheck: 6 cases, 0 failed"
exit $fail
