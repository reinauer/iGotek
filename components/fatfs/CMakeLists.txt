# Takes the place of ESP-IDF's component: the same files, but FatFs itself is
# adjusted first, see adjust.py
idf_build_get_property(idf_path IDF_PATH)
set(original "${idf_path}/components/fatfs")
set(adjusted "${CMAKE_BINARY_DIR}/fatfs")

if(NOT CMAKE_BUILD_EARLY_EXPANSION)
    idf_build_get_property(python PYTHON)
    execute_process(
        COMMAND ${python} "${CMAKE_CURRENT_LIST_DIR}/adjust.py" "${original}/src" "${adjusted}"
        RESULT_VARIABLE failed)
    if(failed)
        message(FATAL_ERROR "FatFs could not be adjusted")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_LIST_DIR}/adjust.py" "${original}/src/ff.c" "${original}/src/ffconf.h")
endif()

idf_component_register(
    SRCS "${adjusted}/ff.c" "${adjusted}/ffunicode.c"
         "${original}/diskio/diskio.c" "${original}/diskio/diskio_rawflash.c"
         "${original}/diskio/diskio_wl.c" "${original}/diskio/diskio_sdmmc.c"
         "${original}/port/freertos/ffsystem.c" "${original}/vfs/vfs_fat.c"
         "${original}/vfs/vfs_fat_sdmmc.c" "${original}/vfs/vfs_fat_spiflash.c"
    INCLUDE_DIRS "${adjusted}" "${original}/diskio" "${original}/vfs"
    REQUIRES wear_levelling sdmmc esp_driver_sdmmc esp_driver_sdspi
    PRIV_REQUIRES vfs esp_driver_gpio)
