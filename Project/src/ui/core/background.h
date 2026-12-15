#ifndef UI_CORE_BACKGROUND_H
#define UI_CORE_BACKGROUND_H

/* Layer 1: wallpaper behind everything (lv_layer_bottom) plus a dim veil.
 * Reads the newest uploaded wallpaper, falling back to assets/wallpaper.jpg.
 * Safe to call from any thread: the reload happens on the next ui timer tick. */
void background_init(void);
void background_request_reload(void);

#endif
