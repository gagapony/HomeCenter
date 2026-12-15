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

/* writes assets/<relpath> (relative to the assets root), e.g. wallpaper uploads */
bool fs_asset_write(const char *relpath, const void *data, size_t len);

/* Prefixes lvgl's stdio driver letter (see LV_FS_STDIO_LETTER in
 * config/lv_conf.h) so lv_fs/lv_image can open `path`. */
const char *fs_lv_path(const char *path, char *buf, size_t cap);

#endif
