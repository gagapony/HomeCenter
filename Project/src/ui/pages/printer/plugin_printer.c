/* Native plugin implementation for @gagapony/3d-printer (ABI v1). */
#include "plugin/plugin_api.h"
#include "ui/pages/printer/printer_page.h"

static bool create(const hc_host_api_t *host, lv_obj_t *parent)
{
    printer_page_build(parent, host);
    return true;
}

static void destroy(void) { printer_page_destroy(); }
static void tick(void) { printer_page_tick(); }

static const hc_plugin_t PLUGIN = {
    .abi_version = HC_PLUGIN_ABI_VERSION,
    .id = "@gagapony/3d-printer",
    .version = "1.3.0",
    .create = create,
    .destroy = destroy,
    .tick = tick,
};

__attribute__((visibility("default"))) const hc_plugin_t *hc_plugin_entry(void)
{
    return &PLUGIN;
}
