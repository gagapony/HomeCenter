#include "hal/fs.h"

#include <stdio.h>
#include <stdlib.h>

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

const char *fs_lv_path(const char *path, char *buf, size_t cap)
{
    snprintf(buf, cap, "%c:%s", LV_FS_STDIO_LETTER, path);
    return buf;
}
