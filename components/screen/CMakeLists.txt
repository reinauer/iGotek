if(CONFIG_IGOTEK_SCREEN)
    set(srcs src/screen.cpp src/main_screen.cpp src/settings_screen.cpp src/setup_screen.cpp src/disk_screen.cpp src/letters.c src/lvgl_memory.c src/splash_image.c src/panel_commands.c)
endif()
idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "include"
    REQUIRES core lvgl
    PRIV_REQUIRES esp_lcd_axs15231b esp_lcd esp_timer esp_driver_spi esp_driver_i2c esp_driver_ledc)
if(CONFIG_IGOTEK_SCREEN)
    # LVGL comes later when linking, and needs this
    target_link_libraries(${COMPONENT_LIB} INTERFACE "-u lv_malloc_core")
endif()
