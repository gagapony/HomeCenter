cmake_minimum_required(VERSION 3.16)
project(HomeCtl VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Canonical target architecture. Toolchain files set CMAKE_SYSTEM_PROCESSOR;
# this is also the suffix used for plugins and release artifacts.
string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" HC_PROCESSOR)
if(HC_PROCESSOR MATCHES "^(x86_64|amd64|x86)$")
  set(HC_ARCH x86_64)
elseif(HC_PROCESSOR MATCHES "^(aarch64|arm64)$")
  set(HC_ARCH aarch64)
elseif(HC_PROCESSOR MATCHES "^(armv7l|armv7|arm|armhf)$")
  set(HC_ARCH armv7l)
else()
  message(FATAL_ERROR
    "Unsupported target architecture '${CMAKE_SYSTEM_PROCESSOR}'. "
    "Use one of: x86_64, aarch64, armv7l.")
endif()

set(HOMECTL_TARGET_ARCH "${HC_ARCH}" CACHE STRING
    "Target architecture label (derived from CMAKE_SYSTEM_PROCESSOR)" FORCE)
set_property(CACHE HOMECTL_TARGET_ARCH PROPERTY STRINGS x86_64 aarch64 armv7l)
message(STATUS "HomeCtl target architecture: ${HOMECTL_TARGET_ARCH}")

# GPU rendering: LVGL's Linux DRM/EGL display driver with the NanoVG renderer
# on the Mali-G52.  The reference RK3566 rootfs ships libmali, libdrm and
# libgbm; other targets keep the software framebuffer.  Default to enabled only
# for a native aarch64 build, where the system libdrm/libgbm match the target.
set(_hc_gpu_default OFF)
if(HC_ARCH STREQUAL "aarch64" AND CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
  set(_hc_gpu_default ON)
endif()
option(HOMECTL_GPU "Use Mali GPU/NanoVG/DRM for the physical display" ${_hc_gpu_default})
if(HOMECTL_GPU AND NOT HC_ARCH STREQUAL "aarch64")
  message(FATAL_ERROR "HOMECTL_GPU is only supported for aarch64 builds")
endif()
if(HOMECTL_GPU)
  add_compile_definitions(HOMECTL_GPU=1)
  # Tell LVGL's CMake dependency resolver which system libraries it needs.
  set(CONFIG_LV_USE_LINUX_DRM ON CACHE BOOL "" FORCE)
  set(CONFIG_LV_LINUX_DRM_USE_EGL ON CACHE BOOL "" FORCE)
  set(CONFIG_LV_USE_LINUX_DRM_GBM_BUFFERS ON CACHE BOOL "" FORCE)
  set(CONFIG_LV_USE_OPENGLES ON CACHE BOOL "" FORCE)
  set(CONFIG_LV_USE_NANOVG ON CACHE BOOL "" FORCE)
  set(CONFIG_LV_USE_DRAW_NANOVG ON CACHE BOOL "" FORCE)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(HOMECTL_DRM REQUIRED IMPORTED_TARGET libdrm)
  pkg_check_modules(HOMECTL_GBM REQUIRED IMPORTED_TARGET gbm)
else()
  add_compile_definitions(HOMECTL_GPU=0)
  set(CONFIG_LV_USE_LINUX_DRM OFF CACHE BOOL "" FORCE)
  set(CONFIG_LV_LINUX_DRM_USE_EGL OFF CACHE BOOL "" FORCE)
  set(CONFIG_LV_USE_LINUX_DRM_GBM_BUFFERS OFF CACHE BOOL "" FORCE)
  set(CONFIG_LV_USE_OPENGLES OFF CACHE BOOL "" FORCE)
  set(CONFIG_LV_USE_NANOVG OFF CACHE BOOL "" FORCE)
  set(CONFIG_LV_USE_DRAW_NANOVG OFF CACHE BOOL "" FORCE)
endif()

# LVGL source tree, e.g. -DLVGL_DIR=/opt/lvgl
if(NOT LVGL_DIR)
  set(LVGL_DIR "$ENV{LVGL_DIR}")
endif()
if(NOT LVGL_DIR)
  message(FATAL_ERROR "LVGL_DIR is not set (path to an lvgl source checkout)")
endif()

set(LV_BUILD_CONF_PATH "${CMAKE_CURRENT_SOURCE_DIR}/config/lv_conf.h" CACHE PATH "")
set(LV_BUILD_INSTALL OFF CACHE BOOL "")
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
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
  src/hal/power.c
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
  src/ui/core/hud.c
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
target_compile_definitions(config_core PRIVATE
  HOMECTL_PLUGIN_ARCH="${HOMECTL_TARGET_ARCH}")

# assistant service layer
add_library(ai_core STATIC
  src/ai/ai_state.c
  src/ai/ai_client.c
  src/ai/ha_client.c
  src/ai/printer_client.c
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
    OUTPUT_NAME "page-${HOMECTL_TARGET_ARCH}"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugin-modules/${target}")
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_SOURCE_DIR}/plugins/${dest_dir}"
    COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:${target}>"
            "${CMAKE_CURRENT_SOURCE_DIR}/plugins/${dest_dir}/page-${HOMECTL_TARGET_ARCH}.so")
  install(TARGETS ${target} LIBRARY DESTINATION "plugins/${dest_dir}")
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

add_hc_plugin(plugin_home "@gagapony/home-dashboard"
  src/ui/pages/home/plugin_home.c
  src/ui/pages/home/home_page.c)

# --- host executable ---------------------------------------------------------
set(HOMECTL_SOURCES
  src/main.c
  src/app/app.c
  src/app/config.c
  src/app/selftest.c
  src/output/none.c
  src/output/fbdev.c
  src/output/registry.c
)

if(HOMECTL_GPU)
  list(APPEND HOMECTL_SOURCES
    src/hal/glibc_compat.c
  )
endif()

if(HOMECTL_WITH_WEB)
  list(APPEND HOMECTL_SOURCES
    src/output/web/api.c
    src/output/web/http.c
    src/output/web/sha1.c
    src/output/web/web.c
    src/output/web/ws.c
  )
  if(HOMECTL_GPU)
    list(APPEND HOMECTL_SOURCES
      src/output/web/gpu_mirror.c
    )
  endif()
endif()

add_executable(homectl ${HOMECTL_SOURCES})
target_include_directories(homectl PRIVATE src)
if(HOMECTL_GPU)
  target_include_directories(homectl PRIVATE third_party/librga)
endif()
target_compile_options(homectl PRIVATE ${HC_WARNINGS})
# Plugins resolve lvgl / ui_core / ai_core symbols from the executable, so those
# archives are linked whole and the executable exports its symbols.
target_link_libraries(homectl PRIVATE
  $<LINK_LIBRARY:WHOLE_ARCHIVE,ui_core>
  $<LINK_LIBRARY:WHOLE_ARCHIVE,ai_core>
  config_core hal_core lvgl m pthread)
if(HOMECTL_GPU)
  target_sources(homectl PRIVATE src/hal/drm_pace.c src/hal/gpu_masks.c)
  target_link_options(homectl PRIVATE -Wl,--wrap=lv_draw_nanovg_label
    -Wl,--wrap=lv_draw_nanovg_border -Wl,--wrap=lv_draw_nanovg_fill)
  target_link_options(homectl PRIVATE -Wl,--wrap=drmHandleEvent -Wl,--wrap=drmModePageFlip)
  target_link_libraries(homectl PRIVATE PkgConfig::HOMECTL_DRM PkgConfig::HOMECTL_GBM)
endif()
set_target_properties(homectl PROPERTIES ENABLE_EXPORTS ON)
add_dependencies(homectl plugin_printer plugin_ai plugin_home)

if(HOMECTL_WITH_WEB)
  target_compile_definitions(homectl PRIVATE HOMECTL_WITH_WEB=1)
endif()

# static assets next to the binary, so it can be run from the build dir
add_custom_command(TARGET homectl POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_CURRENT_SOURCE_DIR}/web" "$<TARGET_FILE_DIR:homectl>/web"
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_CURRENT_SOURCE_DIR}/assets" "$<TARGET_FILE_DIR:homectl>/assets")

# --- release/install tree ---------------------------------------------------
# `cmake --install` (and CPack) produces a self-contained runtime directory:
# binary, web UI, walls, config, plugins, font and README.
install(TARGETS homectl RUNTIME DESTINATION .)
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/web" DESTINATION .)
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/assets" DESTINATION .)
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/plugins/" DESTINATION plugins
        PATTERN "*.so" EXCLUDE)
install(FILES
          "${CMAKE_CURRENT_SOURCE_DIR}/config/config.json"
          "${CMAKE_CURRENT_SOURCE_DIR}/config/ai.example.json"
        DESTINATION config)
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/config/prompts" DESTINATION config)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/README.md" DESTINATION .)

set(HOMECTL_FONT_FILE "" CACHE FILEPATH
    "TrueType font bundled into the runtime tree (font.ttf)")
if(NOT HOMECTL_FONT_FILE)
  foreach(_hc_font
      "${CMAKE_CURRENT_SOURCE_DIR}/assets/font.ttf"
      "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf")
    if(EXISTS "${_hc_font}")
      set(HOMECTL_FONT_FILE "${_hc_font}")
      break()
    endif()
  endforeach()
endif()
if(HOMECTL_FONT_FILE)
  install(FILES "${HOMECTL_FONT_FILE}" DESTINATION . RENAME font.ttf)
else()
  message(WARNING
    "No TrueType font found; packaged builds will use the built-in LVGL font")
endif()

# --- CPack ------------------------------------------------------------------
set(CPACK_PACKAGE_NAME "homectl")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "HomeCtl LVGL home control panel")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_FILE_NAME
    "homectl-${PROJECT_VERSION}-linux-${HOMECTL_TARGET_ARCH}")
set(CPACK_GENERATOR "TGZ")
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)
set(CPACK_PACKAGE_CHECKSUM "SHA256")
include(CPack)
