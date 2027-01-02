cmake_minimum_required(VERSION 3.31.5)
project(PocketHyrule LANGUAGES C CXX)

set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
add_subdirectory("${POCKET_SDL_SOURCE}" sdl EXCLUDE_FROM_ALL)

get_filename_component(engine "${CMAKE_CURRENT_LIST_DIR}/../../../../.." ABSOLUTE)
# Mirror the desktop Makefile's shared engine and renderer source groups.
file(GLOB engine_sources CONFIGURE_DEPENDS
    "${engine}/src/*.c" "${engine}/snes/*.c"
    "${engine}/hd2d/*.c" "${engine}/hd2d/*.cpp")

add_library(pocket_hyrule SHARED
    ${engine_sources}
    "${engine}/third_party/gl_core/gl_core_3_1.c"
    "${engine}/third_party/opus-1.3.1-stripped/opus_decoder_amalgam.c"
    asset_validation.c bootstrap.c diagnostics.c graphics_check.c graphics_report.c lifecycle.c
    touch_input.c touch_bridge.c touch_session.c settings_navigation.c)
target_include_directories(pocket_hyrule PRIVATE "${engine}" "${CMAKE_CURRENT_LIST_DIR}")
target_compile_features(pocket_hyrule PRIVATE c_std_17 cxx_std_17)
# Preserve symbols and the default simulation flags. Scene capture, HUD
# unpacking and GL submission run on the same thread as terrain construction.
set_source_files_properties("${engine}/hd2d/rooms.cpp" "${engine}/hd2d/terrain.cpp"
    "${engine}/hd2d/scene.c" "${engine}/hd2d/renderer.cpp" PROPERTIES
    COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O2>")
set_source_files_properties("${engine}/hd2d/figures.c" PROPERTIES
    COMPILE_DEFINITIONS POCKET_HYRULE_ANDROID_FIGURES=1)
option(POCKET_TOUCH_GAMEPLAY "Admit gameplay touch after session validation" OFF)
target_compile_definitions(pocket_hyrule PRIVATE SYSTEM_VOLUME_MIXER_AVAILABLE=0
    POCKET_TOUCH_PRESENTATION=1 POCKET_TOUCH_CONFIG=1 POCKET_TOUCH_GAMEPLAY=$<BOOL:${POCKET_TOUCH_GAMEPLAY}>)
target_link_libraries(pocket_hyrule PRIVATE SDL2::SDL2 android log m)
