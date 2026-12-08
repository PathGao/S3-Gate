idf_component_register(SRC_DIRS "." "dials" "dials/assets" "dials/assets/thumbs" "fonts"
                       INCLUDE_DIRS "." "dials" "dials/assets" "dials/assets/thumbs"
                       REQUIRES nvs_flash esp_lcd esp_timer bt esp_app_format esp_pm devlink)
# dial_t 的可选字段（destroy、tap、配色钩子 pal/pal_n）靠位置初始化省略，省略的就是 NULL/0
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-missing-field-initializers)
