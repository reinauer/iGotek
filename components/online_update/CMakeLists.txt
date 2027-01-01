idf_component_register(
    SRCS "firmware_writer.cpp" "online_update.cpp"
    INCLUDE_DIRS "include"
    REQUIRES core gotek_update app_update
    PRIV_REQUIRES bootloader_support esp_app_format esp_http_client esp_timer espressif__cjson mbedtls)
