#ifndef UI_CORE_SHEET_H
#define UI_CORE_SHEET_H

#include <stdbool.h>

#include "lvgl.h"

/* Modal sheet on top of the deck. `build` fills the body area. */
bool ui_sheet_open(const char *title, void (*build)(lv_obj_t *parent));
void ui_sheet_close(void);
bool ui_sheet_visible(void);

/* Optional lifecycle hook set by a sheet's build callback. It runs after the
 * sheet content has been deleted, so a page can drop live widget pointers. */
typedef void (*ui_sheet_close_cb_t)(void *user_data);
void ui_sheet_set_close_cb(ui_sheet_close_cb_t cb, void *user_data);

#endif
