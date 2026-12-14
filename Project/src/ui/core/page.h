#ifndef UI_CORE_PAGE_H
#define UI_CORE_PAGE_H

#include "lvgl.h"

/* One page card. A page module (src/ui/pages/<name>/) exposes exactly one of
 * these. Either `build` draws the body with lvgl widgets, or `image` names a
 * file in the assets folder that is scaled to fit. `settings` is what the
 * header gear opens; NULL hides the gear. */
typedef struct ui_page {
    const char *title;
    const char *subtitle;
    const char *image;
    void (*build)(lv_obj_t *parent);
    void (*settings)(const struct ui_page *page);
} ui_page_t;

#endif
