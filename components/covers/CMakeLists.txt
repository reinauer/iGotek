if(CONFIG_IGOTEK_SD_CARD)
    set(srcs covers.cpp jpeg.cpp)
    set(names names.txt)
endif()
idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "include"
    EMBED_TXTFILES ${names}
    REQUIRES core
    PRIV_REQUIRES esp_http_client esp_rom esp_timer mbedtls)
