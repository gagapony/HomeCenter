/* Native plugin implementation for @gagapony/ai-assistant (ABI v1). */
#include <stdio.h>
#include <unistd.h>

#include "plugin/plugin_api.h"
#include "ui/pages/ai/ai_page.h"

#ifndef LV_FS_STDIO_LETTER
#define LV_FS_STDIO_LETTER 'A'
#endif

static char pet_paths[6][512];
static ai_pet_art_t pet_art;

static const char *pet_path(const hc_host_api_t *host, const char *key, char *out, size_t cap)
{
    const char *name = host->config_get(key, "");
    if (!name || !*name) return NULL;

    char raw[768];
    int n = snprintf(raw, sizeof(raw), "%s/%s", host->plugin_dir, name);
    if (n < 0 || n >= (int)sizeof(raw) || access(raw, R_OK) != 0) return NULL;
    n = snprintf(out, cap, "%c:%s", LV_FS_STDIO_LETTER, raw);
    return (n >= 0 && n < (int)cap) ? out : NULL;
}

static bool create(const hc_host_api_t *host, lv_obj_t *parent)
{
    pet_art.idle = pet_path(host, "pet", pet_paths[0], sizeof(pet_paths[0]));
    pet_art.blink = pet_path(host, "pet_blink", pet_paths[1], sizeof(pet_paths[1]));
    pet_art.greet = pet_path(host, "pet_greet", pet_paths[2], sizeof(pet_paths[2]));
    pet_art.listening = pet_path(host, "pet_listening", pet_paths[3], sizeof(pet_paths[3]));
    pet_art.thinking = pet_path(host, "pet_thinking", pet_paths[4], sizeof(pet_paths[4]));
    pet_art.speaking = pet_path(host, "pet_speaking", pet_paths[5], sizeof(pet_paths[5]));
    ai_page_build(parent, &pet_art);
    return true;
}

static void destroy(void) { ai_page_destroy(); }

static const hc_plugin_t PLUGIN = {
    .abi_version = HC_PLUGIN_ABI_VERSION,
    .id = "@gagapony/ai-assistant",
    .version = "1.0.0",
    .create = create,
    .destroy = destroy,
    .tick = NULL,
};

__attribute__((visibility("default"))) const hc_plugin_t *hc_plugin_entry(void)
{
    return &PLUGIN;
}
