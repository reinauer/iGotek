# Draws the screens on a PC and saves them as pictures
#   cmake -S test/screen -B build-screen && cmake --build build-screen
#   build-screen/screens <folder>
cmake_minimum_required(VERSION 3.20)
project(igotek_screens C CXX)
set(CMAKE_CXX_STANDARD 20)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug)
endif()
include(FetchContent)
set(LV_BUILD_CONF_PATH ${CMAKE_CURRENT_SOURCE_DIR}/lv_conf.h CACHE PATH "")
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "")
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "")
set(CONFIG_LV_USE_THORVG_INTERNAL OFF CACHE BOOL "")
FetchContent_Declare(lvgl GIT_REPOSITORY https://github.com/lvgl/lvgl.git GIT_TAG v9.6.1 GIT_SHALLOW ON)
FetchContent_MakeAvailable(lvgl)
set(COMPONENTS ${CMAKE_CURRENT_SOURCE_DIR}/../../components)
FetchContent_Declare(miniz GIT_REPOSITORY https://github.com/richgel999/miniz.git GIT_TAG 3.0.2 GIT_SHALLOW ON SOURCE_SUBDIR none)
FetchContent_MakeAvailable(miniz)
file(WRITE ${miniz_SOURCE_DIR}/miniz_export.h "#define MINIZ_EXPORT\n")
add_library(miniz_host STATIC ${miniz_SOURCE_DIR}/miniz.c ${miniz_SOURCE_DIR}/miniz_tdef.c ${miniz_SOURCE_DIR}/miniz_tinfl.c)
target_include_directories(miniz_host SYSTEM PUBLIC ${miniz_SOURCE_DIR})

add_executable(screens screens.cpp ${COMPONENTS}/screen/src/main_screen.cpp ${COMPONENTS}/core/src/library.cpp ${COMPONENTS}/core/src/listing.cpp ${COMPONENTS}/core/src/protected_image.cpp
    ${COMPONENTS}/core/src/disk_service.cpp ${COMPONENTS}/core/src/gotek_link.cpp ${COMPONENTS}/core/src/virtual_volume.cpp ${COMPONENTS}/core/src/zip.cpp
    ${COMPONENTS}/screen/src/settings_screen.cpp ${COMPONENTS}/screen/src/setup_screen.cpp ${COMPONENTS}/screen/src/disk_screen.cpp ${COMPONENTS}/screen/src/letters.c
    ${COMPONENTS}/screen/src/splash_image.c)
target_link_libraries(screens PRIVATE miniz_host)
target_include_directories(screens PRIVATE ${COMPONENTS}/screen/include ${COMPONENTS}/core/include)
target_compile_options(screens PRIVATE -Wall -Wextra -fsanitize=address,undefined)
target_link_options(screens PRIVATE -fsanitize=address,undefined)
target_link_libraries(screens PRIVATE lvgl)
