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
    ${CORE}/src/virtual_volume.cpp ${CORE}/src/zip.cpp)
target_include_directories(core PUBLIC ${CORE}/include)
target_link_libraries(core PUBLIC miniz_host)
target_compile_options(core PRIVATE -O1 -Wall -Wextra -Werror -fsanitize=address,undefined)

enable_testing()
foreach(name virtual_volume disk_service library covers kept_disk host_name)
    add_executable(test_${name} test_${name}.cpp)
    target_link_libraries(test_${name} core ff_fatfs)
    target_compile_options(test_${name} PRIVATE -Wall -Wextra -fsanitize=address,undefined)
    target_link_options(test_${name} PRIVATE -fsanitize=address,undefined)
    add_test(NAME ${name} COMMAND test_${name})
endforeach()
# It loses the power hundreds of times
target_compile_options(test_kept_disk PRIVATE -O2)
target_compile_definitions(test_covers PRIVATE COVER_NAMES="${CMAKE_CURRENT_SOURCE_DIR}/../../components/covers/names.txt")

# Used by test/gotek, which runs the real FlashFloppy firmware
add_executable(stick_tool stick_tool.cpp)
target_link_libraries(stick_tool core)
target_link_options(stick_tool PRIVATE -fsanitize=address,undefined)
