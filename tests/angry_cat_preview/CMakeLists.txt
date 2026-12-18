cmake_minimum_required(VERSION 3.20)
project(AngryCatPreview C CXX RC)
set(LV "${CMAKE_CURRENT_SOURCE_DIR}/../../sdk/apps/common/lvgl_v9")
file(GLOB_RECURSE L "${LV}/src/*.c")
list(FILTER L EXCLUDE REGEX "/draw/jl/|/osal/lv_os_jieli")
add_library(lv STATIC ${L} pc.c)
target_compile_definitions(lv PUBLIC LV_CONF_PATH="${CMAKE_CURRENT_SOURCE_DIR}/lv_conf.h" LV_LVGL_H_INCLUDE_SIMPLE)
target_include_directories(lv PUBLIC "${LV}" "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(lv PRIVATE -O2 -include "${CMAKE_CURRENT_SOURCE_DIR}/pc.h")
add_executable(AngryCatPreview WIN32 main.cpp desk.rc)
target_compile_features(AngryCatPreview PRIVATE cxx_std_17)
target_compile_options(AngryCatPreview PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-O2>)
target_link_options(AngryCatPreview PRIVATE -static -s)
target_link_libraries(AngryCatPreview PRIVATE lv gdiplus ole32 gdi32 user32)
set_source_files_properties("${LV}/src/draw/lv_draw_image.c" PROPERTIES COMPILE_DEFINITIONS PREVIEW_IMAGE)

add_executable(bake bake.cpp desk.rc)
target_compile_features(bake PRIVATE cxx_std_17)
target_link_options(bake PRIVATE -static)
target_link_libraries(bake PRIVATE lv gdiplus ole32 gdi32 user32)
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/board_data.c"
    COMMAND "${Python3_EXECUTABLE}" -c "from pathlib import Path; import build; build.cat_asset(Path(r'${CMAKE_CURRENT_BINARY_DIR}/board_data.c'))"
    DEPENDS ../../build.py ../../firmware/codex_pet/assets/angry_cat/desk.bin
            ../../firmware/codex_pet/assets/angry_cat/sound.bin
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../.." VERBATIM)
add_executable(board_test board_test.c "${CMAKE_CURRENT_BINARY_DIR}/board_data.c")
target_link_libraries(board_test PRIVATE lv)
target_compile_options(board_test PRIVATE -UNDEBUG)
