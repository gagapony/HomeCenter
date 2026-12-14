/* HomeCtl - lvgl home panel. This file only parses the config and hands over
 * to the app; everything else lives in src/app, src/ui, src/hal, src/output. */
#include <stdio.h>

#include "app/app.h"
#include "app/config.h"

int main(int argc, char **argv)
{
    app_config_t cfg;
    int rc = app_config_parse(&cfg, argc, argv);
    if (rc == 1) return 0; /* --help */
    if (rc) return rc;
    return app_run(&cfg);
}
