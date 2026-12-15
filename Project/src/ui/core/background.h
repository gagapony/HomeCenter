#ifndef UI_CORE_BACKGROUND_H
#define UI_CORE_BACKGROUND_H

/* Layer 1: wallpaper behind everything (lv_layer_bottom) plus a dim veil.
 * `path` is relative to the working directory; an unreadable file leaves the
 * solid fallback colour. Both calls run on the lvgl thread. */
void background_init(const char *path);
void background_set_path(const char *path);

#endif
