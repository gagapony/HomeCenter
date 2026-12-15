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

# --- layers: hal -> ui_core -> pages; ai_core is the assistant service layer -
add_library(hal_core STATIC
  src/hal/fs.c
  src/hal/input.c
  src/hal/screen.c
)
target_include_directories(hal_core PUBLIC src)
target_link_libraries(hal_core PUBLIC lvgl m pthread)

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

add_library(ai_core STATIC
  src/ai/ai_state.c
  src/ai/ai_client.c
)
target_link_libraries(ai_core PUBLIC hal_core)

# one static lib per page group; pages only see ui_core (+ ai_core for the
# assistant page), never another page, hal, or an output
add_library(page_printer STATIC
  src/ui/pages/printer/printer_page.c
  src/ui/pages/printer/printer_sheets.c
)
add_library(page_ai STATIC
  src/ui/pages/ai/ai_page.c
  src/ui/pages/ai/ai_pet.c
  src/ui/pages/ai/ai_weather.c
)
target_link_libraries(page_printer PRIVATE ui_core)
target_link_libraries(page_ai PRIVATE ui_core ai_core)

# config/plugin layer: host config, plugin scan, admin api helpers
add_library(config_core STATIC
  src/config/json.c
  src/config/config.c
)
target_link_libraries(config_core PUBLIC hal_core pthread)

foreach(t hal_core ui_core ai_core config_core page_printer page_ai)
  target_compile_options(${t} PRIVATE
    -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation
    -Werror=implicit-function-declaration)
endforeach()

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
target_compile_options(homectl PRIVATE
  -Wall -Wextra -Wno-unused-parameter -Werror=implicit-function-declaration)
# pthread is only for the input queue mutex; the web output is what actually
# creates threads.
target_link_libraries(homectl PRIVATE ui_core page_printer page_ai ai_core config_core hal_core lvgl m pthread)

if(HOMECTL_WITH_WEB)
  target_compile_definitions(homectl PRIVATE HOMECTL_WITH_WEB=1)
endif()

# static assets next to the binary, so it can be run from the build dir
add_custom_command(TARGET homectl POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_CURRENT_SOURCE_DIR}/web" "$<TARGET_FILE_DIR:homectl>/web"
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_CURRENT_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:homectl>/assets")
