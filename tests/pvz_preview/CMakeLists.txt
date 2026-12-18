cmake_minimum_required(VERSION 3.20)
project(PvzPreview C)
set(ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(LV "${ROOT}/sdk/apps/common/lvgl_v9")
set(APP "${ROOT}/firmware/codex_pet/pvz")

foreach(ASSET ab_bg.bin ab_sprites.bin ab_bgm.bin)
    configure_file("${APP}/assets/${ASSET}" "${CMAKE_CURRENT_BINARY_DIR}/${ASSET}" COPYONLY)
endforeach()
if(EXISTS "${ROOT}/output/pvz_sd/pvz/misans.ttf")
    configure_file("${ROOT}/output/pvz_sd/pvz/misans.ttf" "${CMAKE_CURRENT_BINARY_DIR}/misans.ttf" COPYONLY)
endif()

file(GLOB_RECURSE LV_SOURCES CONFIGURE_DEPENDS "${LV}/src/*.c")
list(FILTER LV_SOURCES EXCLUDE REGEX "/draw/jl/|/osal/lv_os_jieli")
add_library(pvz_lv STATIC ${LV_SOURCES})
target_compile_definitions(pvz_lv PUBLIC LV_CONF_PATH="${CMAKE_CURRENT_SOURCE_DIR}/lv_conf.h" LV_LVGL_H_INCLUDE_SIMPLE)
target_include_directories(pvz_lv PUBLIC "${LV}")
target_compile_options(pvz_lv PRIVATE -O2 -Wno-error=implicit-function-declaration)

set(PVZ_SRCS
    ../lvgl_preview/lvgl_pc.c
    "${APP}/pvz_sound.c"
    "${APP}/pvz_ui.c"
    "${APP}/angry_birds.c"
)

add_executable(pvz_preview main.c ${PVZ_SRCS})
target_include_directories(pvz_preview PRIVATE "${APP}")
target_compile_options(pvz_preview PRIVATE -O2 -Wall -Wextra -Werror)
target_link_libraries(pvz_preview PRIVATE pvz_lv m)

find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(SDL2 QUIET IMPORTED_TARGET sdl2)
endif()
if(SDL2_FOUND)
    add_executable(pvz_sdl_sim sdl_sim.c ${PVZ_SRCS})
    target_include_directories(pvz_sdl_sim PRIVATE "${APP}")
    target_compile_options(pvz_sdl_sim PRIVATE -O2 -Wall -Wextra -Werror)
    target_link_libraries(pvz_sdl_sim PRIVATE pvz_lv PkgConfig::SDL2 m)
endif()

enable_testing()
add_test(NAME pvz_gameplay_regression COMMAND pvz_preview)

add_executable(pvz_install_test install.c)
target_include_directories(pvz_install_test PRIVATE "${APP}")
target_compile_options(pvz_install_test PRIVATE -Wall -Wextra -Werror)
add_test(NAME pvz_install_recovery COMMAND pvz_install_test)

if(UNIX OR WIN32)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME pvz_cdc_protocol COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/test_sync.py")
    endif()
endif()
