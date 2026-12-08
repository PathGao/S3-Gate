# devlink（docs/devlink.md）。CONFIG_DEVLINK 关掉时不编任何源文件，devlink.h 给空函数，也不要 OTA 密钥。
# 直接调 main/ 里的 ble_phone_bin、disp_lock、ride_state_get：main 的这些 .o 本来就被 main.c 拉进链接，
# 组件不能 REQUIRES main，头文件用 PRIV_INCLUDE_DIRS 指过去。
set(priv_inc "${PROJECT_DIR}/main" "${PROJECT_DIR}/main/dials")
if(CONFIG_DEVLINK)
    set(srcs devlink.c dl_ota.c dl_ui.c dl_ring.c dl_ota_sm.c dl_frame.c dl_logq.c dl_ulaw.c dl_cmd.c dl_auto.c
             dl_sig.c dl_valid.c dl_evfmt.c dl_snap.c font_dl_24.c)
    # ota 命令的签名密钥（32 字节原始二进制）放仓库外，构建时生成 build 目录里的 dl_ota_key.h，不进 git
    if(DEFINED ENV{DEVLINK_OTA_KEY_FILE})
        set(key_file "$ENV{DEVLINK_OTA_KEY_FILE}")
    else()
        set(key_file "$ENV{HOME}/.s3gate-devlink/ota.key")
    endif()
    if(NOT EXISTS "${key_file}")
        message(FATAL_ERROR "devlink：找不到 OTA 签名密钥 ${key_file}。生成一个：\n"
                            "  mkdir -p ~/.s3gate-devlink && head -c 32 /dev/urandom > ~/.s3gate-devlink/ota.key && chmod 600 ~/.s3gate-devlink/ota.key\n"
                            "Mac 端签 ota 命令用同一个文件。或用环境变量 DEVLINK_OTA_KEY_FILE 指到别的位置；不要 devlink 就在 menuconfig 关掉 CONFIG_DEVLINK。")
    endif()
    file(READ "${key_file}" key_hex HEX)
    string(LENGTH "${key_hex}" key_len)
    if(NOT key_len EQUAL 64)
        math(EXPR key_bytes "${key_len} / 2")
        message(FATAL_ERROR "devlink：${key_file} 是 ${key_bytes} 字节，要正好 32 字节（head -c 32 /dev/urandom 生成）")
    endif()
    string(REGEX REPLACE "(..)" "0x\\1," key_c "${key_hex}")
    set(key_dir "${CMAKE_CURRENT_BINARY_DIR}/ota_key")
    file(CONFIGURE OUTPUT "${key_dir}/dl_ota_key.h"
         CONTENT "// 构建时从 ${key_file} 生成，不要提交\n#pragma once\n#include <stdint.h>\nstatic const uint8_t DL_OTA_KEY[32] = {${key_c}};\n")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${key_file}")   # 换了密钥文件内容就重新生成
    list(APPEND priv_inc "${key_dir}")
else()
    set(srcs)
endif()
idf_component_register(SRCS ${srcs}
                       INCLUDE_DIRS "include"
                       PRIV_INCLUDE_DIRS ${priv_inc}
                       PRIV_REQUIRES json nvs_flash esp_timer esp_wifi esp_netif esp_event esp_http_client app_update
                                     espcoredump esp_partition spi_flash esp_driver_gpio mbedtls esp_app_format esp_system
                                     lvgl__lvgl)
