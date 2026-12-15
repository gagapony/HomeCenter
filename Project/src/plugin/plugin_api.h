/* HomeCenter plugin ABI (v1) — the contract between the host and a native plugin.
 *
 * A native plugin is a shared library (page-<arch>.so) exporting one symbol:
 *
 *     const hc_plugin_t *hc_plugin_entry(void);
 *
 * It is built against this header + the lvgl/ui-core headers; it does NOT link
 * lvgl or the ui core (the host executable exports those symbols and they are
 * resolved when the plugin is loaded). The host calls create() when the card
 * is built, tick() from the main loop, and destroy() before unloading.
 *
 * Plugin folder layout (plugins/@owner/name/):
 *   plugin.json   manifest: id, name, version, type, impl, icon, description
 *   config.json   user settings handled by the admin page (config_get)
 *   style.json    style overrides applied by the host: accent, accent2
 *   icon.png      optional sidebar icon
 *   page-<arch>.so implementation (x86_64 / aarch64 / armv7l), or page.so */
#ifndef HC_PLUGIN_API_H
#define HC_PLUGIN_API_H

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#define HC_PLUGIN_ABI_VERSION 1u
#define HC_PLUGIN_ENTRY_SYMBOL "hc_plugin_entry"

/* Services provided by the host; valid while the plugin is loaded. */
typedef struct hc_host_api {
    uint32_t abi_version;
    const char *plugin_id;
    const char *plugin_dir; /* folder of this plugin */
    const char *(*config_get)(const char *key, const char *def);
    void (*log)(const char *msg);
} hc_host_api_t;

typedef struct hc_plugin {
    uint32_t abi_version; /* HC_PLUGIN_ABI_VERSION */
    const char *id;       /* "@owner/name", must match plugin.json */
    const char *version;
    /* Build the card content into `parent` (a flex column, sized/padded by the
     * host). Return false if the page cannot be shown. */
    bool (*create)(const hc_host_api_t *host, lv_obj_t *parent);
    /* Optional: release timers / plugin-owned state. Widgets are deleted by
     * the host afterwards. */
    void (*destroy)(void);
    /* Optional: called from the main loop on the lvgl thread. */
    void (*tick)(void);
} hc_plugin_t;

#endif
