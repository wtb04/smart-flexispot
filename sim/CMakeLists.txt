# The panel's screen in a window on the desktop: the real components/ui, drawn
# by LVGL into SDL, with the hardware and the network stubbed. See sim/README.md.
cmake_minimum_required(VERSION 3.16)
project(smart_flexispot_sim C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 23)  # as ESP-IDF builds the firmware
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(ROOT ${CMAKE_CURRENT_LIST_DIR}/..)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
# The screenshots' PNGs, packed by zlib 1.3.1 built here rather than the
# system's, whose deflate on macOS packs the same picture into other bytes than
# Linux's, so a picture taken on a Mac and in CI is the same file.
include(FetchContent)
set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(zlib URL https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.gz
                     URL_HASH SHA256=9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23
                     DOWNLOAD_EXTRACT_TIMESTAMP ON EXCLUDE_FROM_ALL)
FetchContent_MakeAvailable(zlib)
find_package(CURL REQUIRED)  # the live feeds

# The LVGL the firmware builds with: the IDF component manager's copy once a
# firmware build has fetched it, else the same release from GitHub.
set(LV_BUILD_CONF_PATH ${CMAKE_CURRENT_LIST_DIR}/lv_conf.h CACHE PATH "" FORCE)
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_USE_THORVG OFF CACHE BOOL "" FORCE)
set(LV_BUILD_INSTALL OFF CACHE BOOL "" FORCE)
set(LVGL_DIR ${ROOT}/managed_components/lvgl__lvgl CACHE PATH "LVGL's sources")
if(EXISTS ${LVGL_DIR}/lvgl.h)
    add_subdirectory(${LVGL_DIR} lvgl EXCLUDE_FROM_ALL)
else()
    include(FetchContent)
    FetchContent_Declare(lvgl GIT_REPOSITORY https://github.com/lvgl/lvgl.git GIT_TAG v9.6.0
                         GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(lvgl)
endif()
target_link_libraries(lvgl PUBLIC PkgConfig::SDL2)
# No fused multiply-add, which clang on Apple silicon makes of a * b + c and gcc
# on CI's x86 does not: rounded once rather than twice, a blur or a gradient
# came out a shade apart, and the README's pictures with it.
target_compile_options(lvgl PUBLIC -ffp-contract=off)
target_compile_definitions(lvgl PUBLIC LV_INV_BUF_SIZE=64)  # as the firmware's CMakeLists.txt

set(UI_DIR ${ROOT}/components/ui)
file(GLOB UI_SOURCES ${UI_DIR}/core/*.cpp ${UI_DIR}/kit/*.cpp ${UI_DIR}/lab/*.cpp ${UI_DIR}/front/*.cpp
     ${UI_DIR}/fonts/*.c ${UI_DIR}/fonts/*.cpp)
file(GLOB SIM_SOURCES ${CMAKE_CURRENT_LIST_DIR}/*.cpp ${CMAKE_CURRENT_LIST_DIR}/stubs/*.cpp
     ${CMAKE_CURRENT_LIST_DIR}/live/*.cpp)
# What the home page holds, from the room component that fills it on the panel.
set(ROOM_LAYOUT ${ROOT}/components/room/room_layout.cpp)

# The panel's own parsers, which are plain C++ and run here as there: the
# feeds', and Home Assistant's for its notices, with the cJSON ESP-IDF carries.
if(DEFINED ENV{IDF_PATH})
    set(IDF_DIR $ENV{IDF_PATH})
else()
    set(IDF_DIR $ENV{HOME}/esp/esp-idf)
endif()
set(CJSON_DIR ${IDF_DIR}/components/json/cJSON)
if(NOT EXISTS ${CJSON_DIR}/cJSON.c)  # no ESP-IDF here, as in CI: the version it bundles
    include(FetchContent)
    FetchContent_Declare(cjson URL https://github.com/DaveGamble/cJSON/archive/refs/tags/v1.7.19.tar.gz
                         DOWNLOAD_EXTRACT_TIMESTAMP ON)
    FetchContent_Populate(cjson)
    set(CJSON_DIR ${cjson_SOURCE_DIR})
endif()
set_source_files_properties(${CJSON_DIR}/cJSON.c PROPERTIES COMPILE_OPTIONS -w)
set(NET_CORE ${ROOT}/components/net/net_core.cpp)  # the panel's own, under net_desktop.cpp
set(PARSERS ${ROOT}/components/ical/ical_parse.cpp ${ROOT}/components/travel/travel_parse.cpp
    ${ROOT}/components/radar/radar_parse.cpp ${ROOT}/components/radar/radar_trail.cpp
    ${ROOT}/components/weather/weather_parse.cpp
    ${ROOT}/components/hass/hass_protocol.cpp ${CJSON_DIR}/cJSON.c
    ${ROOT}/components/claude/claude.cpp ${ROOT}/components/claude/claude_sessions.cpp)

# stb_image decodes the aircraft photos, the same on every system, so a
# picture comes out the same on macOS as in CI. That one file, as it was then.
set(STB_IMAGE ${CMAKE_BINARY_DIR}/stb/stb_image.h)
if(NOT EXISTS ${STB_IMAGE})
    file(DOWNLOAD https://raw.githubusercontent.com/nothings/stb/21866938dc8288aec83f31bb02e655a0d3847cd7/stb_image.h
         ${STB_IMAGE} EXPECTED_HASH SHA256=dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020)
endif()

add_executable(sim ${SIM_SOURCES} ${UI_SOURCES} ${ROOM_LAYOUT} ${PARSERS} ${NET_CORE})
target_include_directories(sim PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/shim
    ${UI_DIR} ${UI_DIR}/include ${UI_DIR}/fonts ${UI_DIR}/core ${UI_DIR}/kit ${UI_DIR}/front ${UI_DIR}/lab
    ${ROOT}/components/board/include
    ${ROOT}/components/claude/include
    ${ROOT}/components/deskproto/include
    ${ROOT}/components/focus/include
    ${ROOT}/components/hass/include
    ${ROOT}/components/ical ${ROOT}/components/ical/include
    ${ROOT}/components/net/include
    ${ROOT}/components/media/include
    ${ROOT}/components/radar ${ROOT}/components/radar/include
    ${ROOT}/components/room
    ${ROOT}/components/rtc/include
    ${ROOT}/components/travel ${ROOT}/components/travel/include
    ${ROOT}/components/weather ${ROOT}/components/weather/include
    ${ROOT}/components/units/include
    ${CJSON_DIR}
    ${CMAKE_BINARY_DIR}/stb)
target_link_libraries(sim PRIVATE lvgl zlibstatic CURL::libcurl)

# `cmake --build sim/build --target screenshots`: the main views, offline and
# the same each time, into sim/build/screenshots, as CI keeps them.
set(SCENES
    "home|--press amm --shot 2"
    "radar|--page 1 --shot 2"
    "calendar|--page 2 --shot 2"
    "focus|--press amm --tap 70,653 --shot 2"
    "setup|--page 3 --shot 3"
    "diagnostics|--page 3 --tap 987,265 --shot 3"
    "cinema|--press amm --tap 1040,51 --tap 872,187 --shot 3"
    "notice|--press amm --then n --shot 4")
set(SHOTS ${CMAKE_BINARY_DIR}/screenshots)
set(SHOT_COMMANDS COMMAND ${CMAKE_COMMAND} -E make_directory ${SHOTS})
foreach(scene IN LISTS SCENES)
    string(REPLACE "|" ";" parts "${scene}")
    list(GET parts 0 name)
    list(GET parts 1 args)
    separate_arguments(args UNIX_COMMAND "${args}")
    list(APPEND SHOT_COMMANDS COMMAND ${CMAKE_COMMAND} -E env SIM_OFFLINE=1 SIM_CLOCK=9:41
         $<TARGET_FILE:sim> ${args} --out ${SHOTS}/${name}.png)
endforeach()
add_custom_target(screenshots ${SHOT_COMMANDS}
    DEPENDS sim WORKING_DIRECTORY ${CMAKE_CURRENT_LIST_DIR} VERBATIM
    COMMENT "Screenshots of the main views in ${SHOTS}")
