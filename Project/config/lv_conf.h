/* Minimal lv_conf.h: only overrides. Everything else falls back to
 * lvgl's lv_conf_internal.h defaults. Keep in sync with the lvgl tag in
 * docker/Dockerfile. */
#ifndef LV_CONF_H
#define LV_CONF_H

#ifndef HOMECTL_GPU
#define HOMECTL_GPU 0
#endif

/* The RK3566 build drives the panel through LVGL's EGL/NanoVG stack: the GPU
 * renders into the 32-bpp DRM scanout buffers (XRGB8888) and the 2D engine
 * handles the browser mirror.  Software builds keep the tiny RGB565 panel. */
#if HOMECTL_GPU
#define LV_COLOR_FORMAT_DEFAULT LV_COLOR_FORMAT_ARGB8888
#define LV_USE_FLOAT 1
#define LV_USE_MATRIX 1
#define LV_DRAW_TRANSFORM_USE_MATRIX 1
#define LV_USE_NANOVG 1
#define LV_USE_DRAW_NANOVG 1
#define LV_NANOVG_BACKEND LV_NANOVG_BACKEND_GLES2
#define LV_USE_OPENGLES 1
#define LV_USE_LINUX_DRM 1
#define LV_LINUX_DRM_AUTO_BACKEND 0
#define LV_LINUX_DRM_BACKEND LV_LINUX_DRM_BACKEND_EGL
#else
#define LV_COLOR_FORMAT_DEFAULT LV_COLOR_FORMAT_RGB565
#endif

/* Sim runs as a normal linux process: pthreads + libc malloc. */
#define LV_USE_OS LV_OS_NONE
#define LV_USE_STDLIB_MALLOC LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB

#define LV_DEF_REFR_PERIOD 16 /* ~60 fps target */

#define LV_USE_SNAPSHOT 1

#define LV_USE_LOG 1
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF 1
#define LV_USE_ASSERT_NULL 1
#define LV_USE_ASSERT_MALLOC 1

#define LV_USE_THEME_DEFAULT 1
#define LV_USE_THEME_SIMPLE 0

/* Latin/digit fallbacks for the CJK truetype font (see load_font). */
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_16 1
#define LV_FONT_MONTSERRAT_20 1
#define LV_FONT_MONTSERRAT_24 1
#define LV_FONT_MONTSERRAT_28 1
#define LV_FONT_MONTSERRAT_32 1
/* Built in CJK font, so Chinese labels just work. Replace with a generated
 * subset font when moving to the real panel (flash size). */
#define LV_FONT_SOURCE_HAN_SANS_SC_14_CJK 1
#define LV_FONT_SOURCE_HAN_SANS_SC_16_CJK 1
#define LV_FONT_DEFAULT &lv_font_source_han_sans_sc_16_cjk

/* Runtime TrueType rendering (stb_truetype inside lvgl, no external lib).
 * Used for proper CJK glyphs; falls back to the built-in CJK subset font. */
#define LV_USE_TINY_TTF 1
/* tiny_ttf reads through lvgl's fs layer: 'A:/abs/path' works when the stdio
 * driver letter is set and its base path is empty. */
#define LV_USE_FS_STDIO 1
#define LV_FS_STDIO_LETTER 'A'
#define LV_FS_STDIO_PATH ""
#define LV_TINY_TTF_FILE_SUPPORT 1
#define LV_TINY_TTF_CACHE_GLYPH_CNT 512

/* Page pictures are decoded at runtime (png/jpg are both built into lvgl,
 * no external lib). Bigger cache = the 5 card images stay decoded. */
#define LV_USE_LODEPNG 1
#define LV_USE_TJPGD 1
/* The GPU page cache adds four decoded 1280x756 ARGB images on top of the
 * wallpaper and cards; keep the whole working set decoded. */
#define LV_CACHE_DEF_SIZE (128 * 1024 * 1024)

#define LV_USE_FLEX 1
#define LV_USE_GRID 1

/* Cards are scaled/transformed -> needs a layer buffer. */
#define LV_DRAW_LAYER_SIMPLE_BUF_SIZE (128 * 1024)
#define LV_DRAW_LAYER_MAX_MEMORY 0

#define LV_USE_SYSMON 0
#define LV_USE_PERF_MONITOR 0
#define LV_USE_MEM_MONITOR 0

#endif /* LV_CONF_H */
