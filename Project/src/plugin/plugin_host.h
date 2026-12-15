#ifndef PLUGIN_HOST_H
#define PLUGIN_HOST_H

#include <stdbool.h>
#include <stdint.h>

#include "config/json.h"
#include "lvgl.h"
#include "plugin/plugin_api.h"

/* Host side of the plugin system:
 *  - scans plugins/@owner/name/ (manifest, config, style, icon)
 *  - loads native implementations (page-<arch>.so) and exposes the C ABI
 *  - serves the admin api (list / save config+style / install / remove)
 * Threading: scan/load/unload and style/config reads happen on the lvgl thread;
 * the admin endpoints run on the output thread and only touch files + flags. */

#define PLUGIN_MAX 32
#define PLUGIN_ID_MAX 64
#define PLUGIN_PATH_MAX 256

#define PLUGIN_CHANGE 1

typedef struct {
    char id[PLUGIN_ID_MAX];
    char name[64];
    char version[16];
    char type[24]; /* "native" | "image" */
    char impl[32]; /* native: base name of the shared object ("page") */
    char description[128];
    char dir[PLUGIN_PATH_MAX];
    char title[64]; /* config.json */
    char subtitle[64];
    char image[PLUGIN_PATH_MAX]; /* resolved picture path (type image) */
    char icon[PLUGIN_PATH_MAX];  /* resolved optional icon path */
    char accent[16];             /* style.json: "#rrggbb" or "" */
    char accent2[16];
    char error[96];

    /* runtime (lvgl thread only) */
    json_value_t *config; /* parsed config.json */
    void *dl;
    const hc_plugin_t *abi;
    bool loaded;
    hc_host_api_t host;
} plugin_info_t;

void plugin_init(const char *plugins_dir);
const char *plugin_plugins_dir(void);

int plugin_scan(plugin_info_t *out, int max);
int plugin_find(const plugin_info_t *list, int n, const char *id);
bool plugin_load(plugin_info_t *p);
void plugin_unload(plugin_info_t *p);

/* makes `p` the plugin that config_get()/log() answer for (lvgl thread) */
void plugin_set_active(plugin_info_t *p);
plugin_info_t *plugin_active(void);

/* admin api (thread safe) */
char *plugin_list_json(void);
bool plugin_save(const char *id, const char *json_body); /* {"config":{..},"style":{..}} */
bool plugin_install(const char *json_body);
bool plugin_remove(const char *id);
bool plugin_asset_save(const char *id, const char *name, const char *b64); /* png/jpg in plugin dir */
int plugin_take_changes(void);

#endif
