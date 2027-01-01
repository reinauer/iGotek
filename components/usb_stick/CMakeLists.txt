idf_component_register(
    SRCS "usb_stick.cpp"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "config"
    REQUIRES core
    PRIV_REQUIRES tinyusb esp_hw_support freertos)

# TinyUSB is configured by our tusb_config.h
idf_component_get_property(tinyusb espressif__tinyusb COMPONENT_LIB)
target_include_directories(${tinyusb} PRIVATE config)
