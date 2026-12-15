/* Native plugin implementation for @gagapony/3d-printer (ABI v1). */
#include "plugin/plugin_api.h"
#include "ui/pages/printer/printer_page.h"

static bool create(const hc_host_api_t *host, lv_obj_t *parent)
{
    (void)host;
    printer_page_build(parent);
    return true;
}

static void destroy(void) { printer_page_destroy(); }

static const hc_plugin_t PLUGIN = {
    .abi_version = HC_PLUGIN_ABI_VERSION,
    .id = "@gagapony/3d-printer",
    .version = "1.0.0",
    .create = create,
    .destroy = destroy,
    .tick = NULL,
};

__attribute__((visibility("default"))) const hc_plugin_t *hc_plugin_entry(void)
{
    return &PLUGIN;
}
