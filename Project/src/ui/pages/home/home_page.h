#ifndef PAGE_HOME_H
#define PAGE_HOME_H

#include "lvgl.h"
#include "plugin/plugin_api.h"

/* Native smart-home device grid plugin (@gagapony/home-dashboard). */
void home_page_build(lv_obj_t *parent, const hc_host_api_t *host);
void home_page_tick(void);
void home_page_destroy(void);

#endif
