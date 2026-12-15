#include "hal/fs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef LV_FS_STDIO_LETTER
#define LV_FS_STDIO_LETTER 'A'
#endif

const char *fs_assets_root(void)
{
    const char *d = getenv("HOMECTL_ASSETS");
    return d && *d ? d : "assets";
}

const char *fs_font_path(void)
{
    const char *f = getenv("HOMECTL_FONT");
    return f && *f ? f : NULL;
}

const char *fs_bridge_url(void)
{
    const char *u = getenv("HOMECTL_BRIDGE");
    return u && *u ? u : "http://127.0.0.1:8787";
}

bool fs_exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

bool fs_asset_write(const char *relpath, const void *data, size_t len)
{
    char path[600];
    snprintf(path, sizeof(path), "%s/%s", fs_assets_root(), relpath);
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(data, 1, len, f) == len;
    fclose(f);
    return ok;
}

const char *fs_lv_path(const char *path, char *buf, size_t cap)
{
    snprintf(buf, cap, "%c:%s", LV_FS_STDIO_LETTER, path);
    return buf;
}
