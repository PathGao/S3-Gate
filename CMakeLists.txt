cmake_minimum_required(VERSION 3.16)
set(PROJECT_VER "0.1.0")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(S3-Gate)

# 开机提速（S2，2026-12-08）：IDF 启动阶段这几个组件的 INFO 日志（应用信息、堆、PSRAM、flash、主任务，约 30 行）
# 编译时只留 WARN 以上。115200 串口一行约 5 ms，打印时 CPU 在等串口。只动这几个组件：全局级别仍是 INFO，
# 我们自己 main/ 的 ESP_LOGI（mem、push、map 等排障日志）照常打；调频那行「pm: Frequency switching config」也留着。
# 2 = ESP_LOG_WARN（用数字，预处理里也能比较）
foreach(c esp_system esp_app_format esp_psram heap spi_flash freertos)
    idf_component_get_property(lib ${c} COMPONENT_LIB)
    target_compile_definitions(${lib} PRIVATE LOG_LOCAL_LEVEL=2)
endforeach()
