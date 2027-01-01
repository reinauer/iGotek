# Tests that run on a PC, without a board:
#   cmake -S test/host -B build-host && cmake --build build-host && ctest --test-dir build-host
cmake_minimum_required(VERSION 3.20)
project(igotek_host_tests C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Our volume is read by FlashFloppy's own copy of FatFs. To use a local clone:
# -DFETCHCONTENT_SOURCE_DIR_FLASHFLOPPY=<folder>
include(FetchContent)
FetchContent_Declare(flashfloppy
    GIT_REPOSITORY https://github.com/reinauer/flashfloppy.git
    GIT_TAG igotek
    GIT_SHALLOW ON
    SOURCE_SUBDIR none)
FetchContent_MakeAvailable(flashfloppy)
set(FATFS ${flashfloppy_SOURCE_DIR}/src/fatfs)
add_library(ff_fatfs STATIC ${FATFS}/ff.c ${FATFS}/ffunicode.c)
target_include_directories(ff_fatfs SYSTEM PUBLIC ${FATFS})
# Configured as in FlashFloppy's main firmware
target_compile_definitions(ff_fatfs PUBLIC TARGET=1 TARGET_bootloader=2)
target_compile_options(ff_fatfs PRIVATE -w -include ${CMAKE_CURRENT_SOURCE_DIR}/ff_port.h)

# The board has this one in its ROM
FetchContent_Declare(miniz GIT_REPOSITORY https://github.com/richgel999/miniz.git GIT_TAG 3.0.2 GIT_SHALLOW ON SOURCE_SUBDIR none)
FetchContent_MakeAvailable(miniz)
file(WRITE ${miniz_SOURCE_DIR}/miniz_export.h "#define MINIZ_EXPORT\n")
add_library(miniz_host STATIC ${miniz_SOURCE_DIR}/miniz.c ${miniz_SOURCE_DIR}/miniz_tdef.c ${miniz_SOURCE_DIR}/miniz_tinfl.c)
target_include_directories(miniz_host SYSTEM PUBLIC ${miniz_SOURCE_DIR})

set(CORE ../../components/core)
add_library(core STATIC ${CORE}/src/amiga_disk.cpp ${CORE}/src/cover_names.cpp ${CORE}/src/disk_service.cpp
    ${CORE}/src/gotek_link.cpp ${CORE}/src/host_name.cpp ${CORE}/src/kept_disk.cpp ${CORE}/src/library.cpp ${CORE}/src/listing.cpp ${CORE}/src/picture.cpp ${CORE}/src/protected_image.cpp
    ${CORE}/src/virtual_volume.cpp ${CORE}/src/web_login.cpp ${CORE}/src/zip.cpp)
target_include_directories(core PUBLIC ${CORE}/include)
target_link_libraries(core PUBLIC miniz_host)
target_compile_options(core PRIVATE -O1 -Wall -Wextra -Werror -fsanitize=address,undefined)

enable_testing()
foreach(name virtual_volume disk_service library covers kept_disk host_name web_login)
    add_executable(test_${name} test_${name}.cpp)
    target_link_libraries(test_${name} core ff_fatfs)
    target_compile_options(test_${name} PRIVATE -Wall -Wextra -fsanitize=address,undefined)
    target_link_options(test_${name} PRIVATE -fsanitize=address,undefined)
    add_test(NAME ${name} COMMAND test_${name})
endforeach()
# The SD card, with ESP-IDF's FatFs as adjusted for the board. To use a local ESP-IDF:
# set IDF_PATH
set(IDF_FATFS $ENV{IDF_PATH}/components/fatfs)
if(NOT EXISTS ${IDF_FATFS}/src/ff.c)
    set(IDF_FATFS ${CMAKE_BINARY_DIR}/idf-fatfs)
    foreach(file src/ff.c src/ff.h src/ffconf.h src/ffunicode.c src/diskio.h port/linux/ffsystem.c)
        if(NOT EXISTS ${IDF_FATFS}/${file})
            file(DOWNLOAD https://raw.githubusercontent.com/espressif/esp-idf/v5.5.7/components/fatfs/${file} ${IDF_FATFS}/${file} STATUS status)
            list(GET status 0 failed)
            if(failed)
                file(REMOVE ${IDF_FATFS}/${file})
                message(FATAL_ERROR "Cannot download ${file}: ${status}")
            endif()
        endif()
    endforeach()
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(ADJUSTED ${CMAKE_BINARY_DIR}/fatfs)
set(ADJUST ${CMAKE_CURRENT_SOURCE_DIR}/../../components/fatfs/adjust.py)
execute_process(COMMAND ${Python3_EXECUTABLE} ${ADJUST} ${IDF_FATFS}/src ${ADJUSTED} RESULT_VARIABLE failed)
if(failed)
    message(FATAL_ERROR "FatFs could not be adjusted")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${ADJUST})
set(SD_CARD ../../components/sd_card)
add_executable(test_fat_files test_fat_files.cpp ${SD_CARD}/fat_files.cpp ${ADJUSTED}/ff.c ${ADJUSTED}/ffunicode.c ${IDF_FATFS}/port/linux/ffsystem.c)
# sdkconfig.h
target_include_directories(test_fat_files PRIVATE fatfs ${SD_CARD}/include)
target_include_directories(test_fat_files SYSTEM PRIVATE ${ADJUSTED})
target_link_libraries(test_fat_files core)
set_source_files_properties(${ADJUSTED}/ff.c ${ADJUSTED}/ffunicode.c ${IDF_FATFS}/port/linux/ffsystem.c PROPERTIES COMPILE_OPTIONS "-w")
target_compile_options(test_fat_files PRIVATE -O2 -Wall -Wextra -fsanitize=address,undefined)
target_link_options(test_fat_files PRIVATE -fsanitize=address,undefined)
add_test(NAME exfat COMMAND test_fat_files exfat)
add_test(NAME fat32 COMMAND test_fat_files fat32)
# It loses the power hundreds of times
target_compile_options(test_kept_disk PRIVATE -O2)
target_compile_definitions(test_covers PRIVATE COVER_NAMES="${CMAKE_CURRENT_SOURCE_DIR}/../../components/covers/names.txt")

# Used by test/gotek, which runs the real FlashFloppy firmware
add_executable(stick_tool stick_tool.cpp)
target_link_libraries(stick_tool core)
target_link_options(stick_tool PRIVATE -fsanitize=address,undefined)
