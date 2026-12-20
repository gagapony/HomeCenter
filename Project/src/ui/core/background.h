#ifndef UI_CORE_BACKGROUND_H
#define UI_CORE_BACKGROUND_H

#include <stdbool.h>

#include "lvgl.h"

/* Layer 1: wallpaper behind everything (lv_layer_bottom) plus a dim veil.
 * `path` is relative to the working directory; an unreadable file leaves the
 * solid fallback colour. Both calls run on the lvgl thread. */
void background_init(const char *path);
void background_set_path(const char *path);
lv_obj_t *background_layer_obj(void);
void background_set_visible(bool visible);

/* The decoded wallpaper as an lvgl image descriptor (NULL when no wallpaper
 * is available).  Deck plates reuse it as an opaque backdrop so cards never
 * show the page behind them, only the wallpaper they sit on.  The generation
 * changes every time the file is (re)loaded. */
const lv_image_dsc_t *background_wallpaper_src(void);
uint32_t background_wallpaper_generation(void);

#endif
