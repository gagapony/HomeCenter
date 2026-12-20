/* Native plugin implementation for @gagapony/home-dashboard (ABI v1). */
#include "plugin/plugin_api.h"
#include "ui/pages/home/home_page.h"

static bool create(const hc_host_api_t *host, lv_obj_t *parent)
{
    home_page_build(parent, host);
    return true;
}

static void destroy(void) { home_page_destroy(); }
static void tick(void) { home_page_tick(); }

static const hc_plugin_t PLUGIN = {
    .abi_version = HC_PLUGIN_ABI_VERSION,
    .id = "@gagapony/home-dashboard",
    .version = "1.1.0",
    .create = create,
    .destroy = destroy,
    .tick = tick,
};

__attribute__((visibility("default"))) const hc_plugin_t *hc_plugin_entry(void)
{
    return &PLUGIN;
}
