cmake_minimum_required(VERSION 3.16)
project(HomeCtl VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# LVGL source tree, e.g. -DLVGL_DIR=/opt/lvgl
if(NOT LVGL_DIR)
  set(LVGL_DIR "$ENV{LVGL_DIR}")
endif()
if(NOT LVGL_DIR)
  message(FATAL_ERROR "LVGL_DIR is not set (path to an lvgl source checkout)")
endif()

set(LV_BUILD_CONF_PATH "${CMAKE_CURRENT_SOURCE_DIR}/config/lv_conf.h" CACHE PATH "")
set(LV_BUILD_INSTALL OFF CACHE BOOL "")
add_subdirectory("${LVGL_DIR}" "${CMAKE_BINARY_DIR}/lvgl")

# The browser screencast output is optional: -DHOMECTL_WITH_WEB=OFF builds a
# plain lvgl app with no sockets, no threads, no http.
option(HOMECTL_WITH_WEB "Build the browser screencast screen output" ON)
# Audio backend: OFF = simulator (tap = wake word, synthetic sine speech),
# ON = hardware/KWS backend template in src/hal/audio_hw_arm.c (HOMECTL_AUDIO_HW=1).
option(HOMECTL_AUDIO_HW "Use the hardware audio/KWS backend" OFF)

set(HC_WARNINGS -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation
    -Werror=implicit-function-declaration)

# --- layers ----------------------------------------------------------------
# hal: host/hardware boundary (screen, input, fs)
if(HOMECTL_AUDIO_HW)
  set(HC_AUDIO_BACKEND src/hal/audio_hw_arm.c)
else()
  set(HC_AUDIO_BACKEND src/hal/audio_hw_mock.c)
endif()
add_library(hal_core STATIC
  src/hal/fs.c
  src/hal/input.c
  src/hal/screen.c
  src/hal/audio.c
  ${HC_AUDIO_BACKEND}
)
target_include_directories(hal_core PUBLIC src)
target_compile_definitions(hal_core PUBLIC HOMECTL_AUDIO_HW=$<BOOL:${HOMECTL_AUDIO_HW}>)
target_link_libraries(hal_core PUBLIC lvgl m pthread)

# ui core: theme/tokens, glass, background, widgets, sheet, stage, status bar
add_library(ui_core STATIC
  src/ui/core/theme.c
  src/ui/core/glass.c
  src/ui/core/background.c
  src/ui/core/widgets.c
  src/ui/core/sheet.c
  src/ui/core/shell.c
  src/ui/core/deck.c
  src/ui/core/status_bar.c
)
target_link_libraries(ui_core PUBLIC lvgl m hal_core)

# config + plugin host: host config, plugin scan/load/unload, admin helpers
add_library(config_core STATIC
  src/config/json.c
  src/config/fsutil.c
  src/config/config.c
  src/plugin/plugin_host.c
)
target_link_libraries(config_core PUBLIC hal_core ${CMAKE_DL_LIBS} pthread)

# assistant service layer
add_library(ai_core STATIC
  src/ai/ai_state.c
  src/ai/ai_client.c
  src/ai/ai_voice.c
)
target_link_libraries(ai_core PUBLIC hal_core config_core)

foreach(t hal_core ui_core ai_core config_core)
  target_compile_options(${t} PRIVATE ${HC_WARNINGS})
endforeach()

# --- native plugins: one shared object per page, loaded at runtime via dlopen
# Symbols from lvgl/ui_core/ai_core are resolved from the host executable
# (ENABLE_EXPORTS), so plugins are not linked against them.
function(add_hc_plugin target dest_dir)
  add_library(${target} MODULE ${ARGN})
  target_include_directories(${target} PRIVATE src config ${LVGL_DIR} ${LVGL_DIR}/include)
  target_compile_definitions(${target} PRIVATE
    LV_CONF_PATH="${CMAKE_CURRENT_SOURCE_DIR}/config/lv_conf.h"
    LV_LVGL_H_INCLUDE_SIMPLE)
  target_compile_options(${target} PRIVATE ${HC_WARNINGS})
  set_target_properties(${target} PROPERTIES
    PREFIX ""
    OUTPUT_NAME "page-${CMAKE_SYSTEM_PROCESSOR}"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugin-modules/${target}")
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_SOURCE_DIR}/plugins/${dest_dir}"
    COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:${target}>"
            "${CMAKE_CURRENT_SOURCE_DIR}/plugins/${dest_dir}/page-${CMAKE_SYSTEM_PROCESSOR}.so")
endfunction()

add_hc_plugin(plugin_printer "@gagapony/3d-printer"
  src/ui/pages/printer/plugin_printer.c
  src/ui/pages/printer/printer_page.c
  src/ui/pages/printer/printer_sheets.c)

add_hc_plugin(plugin_ai "@gagapony/ai-assistant"
  src/ui/pages/ai/plugin_ai.c
  src/ui/pages/ai/ai_page.c
  src/ui/pages/ai/ai_pet.c
  src/ui/pages/ai/ai_weather.c)

# --- host executable ---------------------------------------------------------
set(HOMECTL_SOURCES
  src/main.c
  src/app/app.c
  src/app/config.c
  src/app/selftest.c
  src/output/none.c
  src/output/registry.c
)

if(HOMECTL_WITH_WEB)
  list(APPEND HOMECTL_SOURCES
    src/output/web/api.c
    src/output/web/http.c
    src/output/web/sha1.c
    src/output/web/web.c
    src/output/web/ws.c
  )
endif()

add_executable(homectl ${HOMECTL_SOURCES})
target_include_directories(homectl PRIVATE src)
target_compile_options(homectl PRIVATE ${HC_WARNINGS})
# Plugins resolve lvgl / ui_core / ai_core symbols from the executable, so those
# archives are linked whole and the executable exports its symbols.
target_link_libraries(homectl PRIVATE
  $<LINK_LIBRARY:WHOLE_ARCHIVE,ui_core>
  $<LINK_LIBRARY:WHOLE_ARCHIVE,ai_core>
  config_core hal_core lvgl m pthread)
set_target_properties(homectl PROPERTIES ENABLE_EXPORTS ON)
add_dependencies(homectl plugin_printer plugin_ai)

if(HOMECTL_WITH_WEB)
  target_compile_definitions(homectl PRIVATE HOMECTL_WITH_WEB=1)
endif()

# static assets next to the binary, so it can be run from the build dir
add_custom_command(TARGET homectl POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_CURRENT_SOURCE_DIR}/web" "$<TARGET_FILE_DIR:homectl>/web"
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_CURRENT_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:homectl>/assets")
