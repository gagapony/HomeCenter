#ifndef CONFIG_CONFIG_H
#define CONFIG_CONFIG_H

#include <stdbool.h>
#include <stdint.h>

/* Host config + plugin discovery.
 *
 * On-disk layout (relative to the working directory, overridable in app config):
 *   config/config.json                      host settings (port, allow list, wallpaper, page order)
 *   plugins/@owner/<name>/plugin.json       plugin manifest (id, name, version, type, description)
 *   plugins/@owner/<name>/config.json       plugin settings (title, subtitle, image, ...)
 *   plugins/@owner/<name>/<assets>          card.png etc.
 *
 * All admin api handlers run on the output thread; the ui thread applies changes
 * after polling config_take_changes(), so nothing here touches lvgl. */

#define CONFIG_ID_MAX 64
#define CONFIG_PATH_MAX 256
#define CONFIG_MAX_PAGES 16
#define CONFIG_MAX_ALLOW 16
#define CONFIG_MAX_PLUGINS 32

typedef struct {
    int port; /* 0 = unset, fall back to env/arg default */
    char allow[CONFIG_MAX_ALLOW][64]; /* ip or cidr; empty = allow all */
    int allow_n;
    char wallpaper[CONFIG_PATH_MAX];  /* relative to the working directory */
    char pages[CONFIG_MAX_PAGES][CONFIG_ID_MAX];
    int pages_n;
} config_host_t;

typedef struct {
    char id[CONFIG_ID_MAX];
    char name[64];
    char version[16];
    char type[32];        /* builtin:printer | builtin:ai | image */
    char description[128];
    char dir[CONFIG_PATH_MAX];
    char title[64];       /* from config.json */
    char subtitle[64];
    char image[CONFIG_PATH_MAX]; /* resolved image path for type "image" */
    char error[96];       /* non-empty: this plugin cannot be used */
} config_plugin_t;

#define CONFIG_CHANGE_PAGES 1
#define CONFIG_CHANGE_WALLPAPER 2
#define CONFIG_CHANGE_PLUGINS 4

void config_init(const char *config_dir, const char *plugins_dir);
const char *config_config_dir(void);
const char *config_plugins_dir(void);

/* Snapshot of the host config (thread safe). */
void config_host(config_host_t *out);
/* Scans the plugins dir, sorted by id. Returns the number found. */
int config_plugins_scan(config_plugin_t *out, int max);
int config_plugin_find(const config_plugin_t *list, int n, const char *id);

/* Bitmask of CONFIG_CHANGE_* since the last call (ui thread). */
int config_take_changes(void);

/* --- admin api (thread safe) --- */
char *config_host_json(void);    /* malloc'd, caller frees */
char *config_plugins_json(void); /* malloc'd, caller frees */
bool config_apply_json(const char *body);
bool config_plugin_set_config(const char *id, const char *json_body);
bool config_plugin_install(const char *json_body);
bool config_plugin_remove(const char *id);
bool config_set_wallpaper(const char *path);
bool config_ip_allowed(uint32_t ip_be);

#endif
