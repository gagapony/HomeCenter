#include "hal/fs.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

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

/* seq of "wallpaper-<n>.<ext>", 0 when the name does not match */
static int wallpaper_seq(const char *name, char *ext, size_t extcap)
{
    if (strncmp(name, "wallpaper-", 10) != 0) return 0;
    char *end = NULL;
    long v = strtol(name + 10, &end, 10);
    if (!end || *end != '.' || v <= 0) return 0;
    if (ext && extcap) snprintf(ext, extcap, "%s", end + 1);
    return (int)v;
}

static void wallpaper_scan(int *best_seq, char *best, size_t cap, bool drop)
{
    char dir[512];
    snprintf(dir, sizeof(dir), "%s", fs_assets_root());
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        char ext[8] = {0};
        int seq = wallpaper_seq(e->d_name, ext, sizeof(ext));
        if (!seq) continue;
        if (drop) {
            char p[1024];
            snprintf(p, sizeof(p), "%s/%s", dir, e->d_name);
            remove(p);
            continue;
        }
        if (seq > *best_seq) {
            *best_seq = seq;
            snprintf(best, cap, "%s/%s", dir, e->d_name);
        }
    }
    closedir(d);
}

bool fs_wallpaper_latest(char *out, size_t cap)
{
    int seq = 0;
    char best[1024] = "";
    wallpaper_scan(&seq, best, sizeof(best), false);
    if (seq <= 0) return false;
    snprintf(out, cap, "%s", best);
    return true;
}

bool fs_wallpaper_store(const void *data, size_t len, const char *ext, char *out, size_t cap)
{
    int seq = 0;
    char tmp[1024] = "";
    wallpaper_scan(&seq, tmp, sizeof(tmp), false);
    wallpaper_scan(&seq, tmp, sizeof(tmp), true); /* drop older uploads */
    snprintf(out, cap, "%s/wallpaper-%d.%s", fs_assets_root(), seq + 1, ext);
    FILE *f = fopen(out, "wb");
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
