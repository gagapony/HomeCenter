/* Native plugin implementation for @gagapony/ai-assistant (ABI v1). */
#include <stdio.h>

#include "plugin/plugin_api.h"
#include "ui/pages/ai/ai_page.h"

#ifndef LV_FS_STDIO_LETTER
#define LV_FS_STDIO_LETTER 'A'
#endif

static char pet_path[512];

static bool create(const hc_host_api_t *host, lv_obj_t *parent)
{
    const char *pet = host->config_get("pet", "");
    pet_path[0] = '\0';
    if (pet && *pet)
        snprintf(pet_path, sizeof(pet_path), "%c:%s/%s", LV_FS_STDIO_LETTER, host->plugin_dir,
                 pet);
    ai_page_build(parent, pet_path[0] ? pet_path : NULL);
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
