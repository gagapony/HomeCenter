#ifndef APP_APP_H
#define APP_APP_H

#include <stdbool.h>

#include "app/config.h"

int app_run(const app_config_t *cfg);

/* One main loop iteration: render, ui tick, then let the screen output push
 * whatever changed. */
void app_pump(void);

bool app_should_quit(void);

#endif
