#ifndef CONFIG_CONFIG_H
#define CONFIG_CONFIG_H

#include <stdbool.h>
#include <stdint.h>

/* Host config (config/config.json): server port, ip allow list, wallpaper,
 * page order. Plugins live in src/plugin/ (see plugin_host.h). */

#define CONFIG_ID_MAX 64
#define CONFIG_PATH_MAX 256
#define CONFIG_MAX_PAGES 16
#define CONFIG_MAX_ALLOW 16

typedef struct {
    int port; /* web/admin port; 0 = unset */
    char allow[CONFIG_MAX_ALLOW][64]; /* ip or cidr; empty = allow all */
    int allow_n;
    char wallpaper[CONFIG_PATH_MAX]; /* relative to the working directory */
    char pages[CONFIG_MAX_PAGES][CONFIG_ID_MAX]; /* plugin ids, in card order */
    int pages_n;
} config_host_t;

#define CONFIG_CHANGE_PAGES 1
#define CONFIG_CHANGE_WALLPAPER 2
#define CONFIG_CHANGE_AI 4

/* Device-side slice of config/ai.json (the rest is read by the bridge). */
typedef struct {
    char wake_word[64];
    char bridge[256];  /* empty = use HOMECTL_BRIDGE / default */
    char location[128]; /* weather address */
} config_ai_t;

void config_init(const char *config_dir, const char *plugins_dir);
const char *config_config_dir(void);
const char *config_plugins_dir(void);

void config_host(config_host_t *out); /* snapshot (thread safe) */
int config_take_changes(void);        /* CONFIG_CHANGE_* bitmask, lvgl thread */

/* --- admin api (thread safe) --- */
char *config_host_json(void); /* malloc'd */
bool config_apply_json(const char *body);
bool config_set_wallpaper(const char *path);
bool config_ip_allowed(uint32_t ip_be);
bool config_valid_id(const char *id);

/* AI settings (config/ai.json) + prompts (config/prompts/<name>.md) */
void config_ai(config_ai_t *out); /* snapshot (thread safe) */
char *config_ai_admin_json(void); /* {"config":{...},"prompts":{name:text}} */
bool config_ai_admin_save(const char *body);

#endif
