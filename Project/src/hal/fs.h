#ifndef HAL_FS_H
#define HAL_FS_H

#include <stdbool.h>
#include <stddef.h>

/* The only place that knows about the host filesystem. The ui layer asks here
 * instead of calling getenv()/access() itself. */

/* HOMECTL_ASSETS, default "assets". */
const char *fs_assets_root(void);

/* HOMECTL_FONT, or NULL. */
const char *fs_font_path(void);

/* HOMECTL_BRIDGE, default "http://127.0.0.1:8787" (the ai bridge service). */
const char *fs_bridge_url(void);

bool fs_exists(const char *path);

/* newest uploaded wallpaper (assets/wallpaper-N.(jpg|png)), or false */
bool fs_wallpaper_latest(char *out, size_t cap);

/* stores an uploaded wallpaper as the new newest one, dropping older uploads.
 * `ext` is "jpg" or "png". Returns the file path in `out`. */
bool fs_wallpaper_store(const void *data, size_t len, const char *ext, char *out, size_t cap);

/* Prefixes lvgl's stdio driver letter (see LV_FS_STDIO_LETTER in
 * config/lv_conf.h) so lv_fs/lv_image can open `path`. */
const char *fs_lv_path(const char *path, char *buf, size_t cap);

#endif
