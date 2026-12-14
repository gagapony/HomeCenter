#ifndef UI_CORE_SHEET_H
#define UI_CORE_SHEET_H

#include <stdbool.h>

#include "lvgl.h"

/* Modal sheet on top of the deck. `build` fills the body area. */
bool ui_sheet_open(const char *title, void (*build)(lv_obj_t *parent));
void ui_sheet_close(void);
bool ui_sheet_visible(void);

#endif
