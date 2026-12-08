#pragma once
// devlink 依赖的构建配置，在实际生效的 sdkconfig 上核（devlink.c 引用；主机测试 test/test_dl_cfgcheck.sh）。
// 为什么要在编译时拦：这几项只在 sdkconfig.defaults 里打开，ESP-IDF 会保留已有 sdkconfig 的旧值。
// 拿关着回滚的旧 sdkconfig 构建，OTA 出来的坏固件启动即崩时不会自动退回旧版本，只能插 USB 救。
#include "sdkconfig.h"

#if defined(CONFIG_DEVLINK)
#if !defined(CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE)
#error "devlink 要求 CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y（Bootloader config → Enable app rollback support）。修法：删掉 sdkconfig 让 sdkconfig.defaults 重新生成，或 tools/idf.sh menuconfig 打开它"
#endif
#if !defined(CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH)
#error "devlink 要求 CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH=y（Core dump → Data destination: Flash）。修法：删掉 sdkconfig 让 sdkconfig.defaults 重新生成，或 tools/idf.sh menuconfig 打开它"
#endif
#if !defined(CONFIG_ESP_COREDUMP_DATA_FORMAT_ELF)
#error "devlink 要求 CONFIG_ESP_COREDUMP_DATA_FORMAT_ELF=y（Core dump → Core dump data format: ELF）。修法：删掉 sdkconfig 让 sdkconfig.defaults 重新生成，或 tools/idf.sh menuconfig 打开它"
#endif
#endif
