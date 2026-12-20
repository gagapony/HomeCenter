#ifndef UI_STATUS_BAR_H
#define UI_STATUS_BAR_H

#include <stdbool.h>

#include "lvgl.h"

/* Phone style status bar on lv_layer_top(): clock on the left, wifi + battery
 * on the right. The clock follows the system time; wifi and battery are set by
 * the backend (see status_bar_set_*), placeholders until then. */
void status_bar_build(void);

void status_bar_set_battery(int pct, bool charging);
void status_bar_set_wifi(bool connected);
lv_obj_t *status_bar_obj(void);
void status_bar_set_visible(bool visible);

#endif
