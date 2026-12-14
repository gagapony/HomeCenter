/* The default output: pixels go nowhere. This is what a real panel build
 * looks like — the app runs exactly the same, just without a viewer. */
#include "output/output.h"

static const screen_output_t none_output = {
    .name = "none",
    .damage = NULL,
    .tick = NULL,
    .wants_full_refresh = NULL,
    .shutdown = NULL,
};

const screen_output_t *output_none_create(const output_cfg_t *cfg)
{
    (void)cfg;
    return &none_output;
}
