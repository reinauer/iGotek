idf_component_register(SRCS "main.cpp" PRIV_REQUIRES core usb_stick screen sd_card network gotek_update online_update covers app_update esp_app_format esp_driver_gpio nvs_flash esp_psram esp_partition esp_timer)
# Nothing refers to it, but updates over the network look for it
target_link_options(${COMPONENT_LIB} INTERFACE -uboard_mark)
