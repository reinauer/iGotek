if(CONFIG_IGOTEK_SD_CARD)
    set(srcs sd_card.cpp fat_files.cpp)
endif()
idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "include"
    REQUIRES core
    PRIV_REQUIRES fatfs sdmmc esp_driver_sdmmc)
