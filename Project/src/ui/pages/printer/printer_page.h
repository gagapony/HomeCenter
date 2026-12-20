#ifndef PAGE_PRINTER_H
#define PAGE_PRINTER_H

#include "lvgl.h"
#include "plugin/plugin_api.h"

/* 3D printer page (draws its own widgets; layout ported from KSDIY-F101).
 * Loaded as the native plugin @gagapony/3d-printer. */
void printer_page_build(lv_obj_t *parent, const hc_host_api_t *host);
void printer_page_tick(void);
void printer_page_destroy(void);

#endif
